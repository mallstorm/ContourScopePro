package ms.contour.scope.anon

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import kotlin.concurrent.thread

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28])
class NetworkHealthTest {
    @Test fun socksRequiresARealProtocolResponse() {
        assertTrue(withListener(byteArrayOf(5, 0)))
        assertFalse(withListener("HTTP/1.0 200 OK".toByteArray()))
        assertFalse(withListener(byteArrayOf(5, 2)))
        assertFalse(LoopbackSocksHealth.acceptsNoAuth(0))
    }

    @Test fun officialProbeOnlyAcceptsAnExplicitBoolean() {
        assertTrue(parse("{\"IsTor\":true}"))
        assertFalse(parse("{\"IsTor\":false}"))
    }

    @Test(expected = IOException::class)
    fun redirectDoesNotCountAsAHealthyConnection() {
        TorHealthProbe.parse("HTTP/1.0 302 Found\r\nLocation: https://example.com\r\n\r\n".byteInputStream())
    }

    @Test(expected = IOException::class)
    fun incompleteBodyIsRejected() {
        TorHealthProbe.parse("HTTP/1.0 200 OK\r\nContent-Length: 25\r\n\r\n{\"IsTor\":true}".byteInputStream())
    }

    @Test(expected = IOException::class)
    fun rejectsAnOversizedResponseLine() {
        readProbeLine(("a".repeat(513) + "\r\n").byteInputStream(), 512)
    }

    private fun parse(body: String): Boolean = TorHealthProbe.parse(
        "HTTP/1.0 200 OK\r\nContent-Length: ${body.length}\r\n\r\n$body".byteInputStream(),
    )

    private fun withListener(reply: ByteArray): Boolean =
        ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { server ->
            server.soTimeout = 2_000
            val worker = thread(isDaemon = true) {
                server.accept().use { socket ->
                    socket.soTimeout = 2_000
                    val greeting = ByteArray(3)
                    java.io.DataInputStream(socket.getInputStream()).readFully(greeting)
                    if (greeting.contentEquals(byteArrayOf(5, 1, 0))) socket.getOutputStream().write(reply)
                }
            }
            LoopbackSocksHealth.acceptsNoAuth(server.localPort, 1_000).also { worker.join(2_500) }
        }
}
