package ms.contour.scope.network

import org.junit.Assert.*
import org.junit.Test
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.Executors
import javax.net.SocketFactory

class SafeHttpsPostTest {
    @Test fun proxyConnectIsAuthenticatedWithoutLocalTargetDnsAndTlsFailureDoesNotSendPost() {
        ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { server ->
            val pool=Executors.newSingleThreadExecutor()
            try {
                val seen=pool.submit<String> {
                    server.accept().use { socket ->
                        socket.soTimeout=5000
                        val reader=socket.getInputStream().bufferedReader(Charsets.ISO_8859_1)
                        val lines=generateSequence { reader.readLine() }.takeWhile { it.isNotEmpty() }.toList()
                        // A deliberately non-TLS destination. Real POST bytes must not be sent.
                        socket.getOutputStream().apply {
                            write("HTTP/1.1 200 Connection established\r\n\r\n".toByteArray());flush()
                        }
                        lines.joinToString("\n")
                    }
                }
                val proxy=SafeHttpsPost.LocalProxy(server.localPort,"warp","fixture-pass")
                val failure=runCatching {
                    SafeHttpsPost.onLocalProxy(proxy,"api.fixture.test","https://api.fixture.test/reg",byteArrayOf(1),"fixture")
                }.exceptionOrNull()
                assertTrue(failure is SafeHttpsPost.Failure)
                assertFalse((failure as SafeHttpsPost.Failure).maybeSent)
                val text=seen.get(5,java.util.concurrent.TimeUnit.SECONDS)
                assertTrue(text.startsWith("CONNECT api.fixture.test:443 HTTP/1.1"))
                assertTrue(text.contains("Proxy-Authorization: Basic",ignoreCase=true))
                assertTrue(text.contains(java.util.Base64.getEncoder().encodeToString("warp:fixture-pass".toByteArray())))
                assertFalse(text.contains("POST /reg"))
                assertTrue(runCatching { SafeHttpsPost.onLocalProxy(proxy,"api.fixture.test","https://unrelated.test/reg",byteArrayOf(1),"fixture") }.isFailure)
            } finally { pool.shutdownNow() }
        }
    }
    @Test fun rejectsPlaintextAndPrivateAddressBeforeConnecting() {
        val factory=SocketFactory.getDefault()
        assertTrue(runCatching { SafeHttpsPost.submit("http://public.test/",byteArrayOf(1),"fixture",{ error("must not resolve") },factory) }.isFailure)
        val e=runCatching { SafeHttpsPost.submit("https://public.test/",byteArrayOf(1),"fixture",{ arrayOf(InetAddress.getByName("127.0.0.1")) },factory) }.exceptionOrNull()
        assertTrue(e is SafeHttpsPost.Failure)
        val failure=e as SafeHttpsPost.Failure
        assertEquals(SafeHttpsPost.Phase.DNS,failure.phase)
        assertFalse(failure.maybeSent)
        assertTrue(failure.cause is AddressGuard.BlockedAddress)
    }
}
