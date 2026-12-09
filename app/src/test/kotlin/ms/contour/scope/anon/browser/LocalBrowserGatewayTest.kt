package ms.contour.scope.anon.browser

import org.junit.Assert.*
import org.junit.Test
import java.io.DataInputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

class LocalBrowserGatewayTest {
    @Test fun destinationsArePartitionedAndLanIsBlocked() {
        assertTrue(LocalBrowserMode.WEB.allows("example.org"))
        assertTrue(LocalBrowserMode.TOR.allows("example.org"))
        assertTrue(LocalBrowserMode.TOR.allows("tor.example.onion."))
        assertTrue(LocalBrowserMode.I2P.allows("example.b32.i2p"))
        assertFalse(LocalBrowserMode.WEB.allows("tor.example.onion"))
        assertFalse(LocalBrowserMode.WEB.allows("EXAMPLE.I2P."))
        assertFalse(LocalBrowserMode.TOR.allows("example.i2p"))
        assertFalse(LocalBrowserMode.I2P.allows("example.org"))
        for (host in listOf("localhost", "127.1", "127.0.0.1", "2130706433", "0x7f.0x1", "::1", "router.local", "auth.home.arpa", "bad..example.com")) {
            for (mode in LocalBrowserMode.entries) assertFalse(host, mode.allows(host))
        }
        assertFalse(LocalBrowserMode.publicAddress(InetAddress.getByName("10.0.0.1")))
        assertFalse(LocalBrowserMode.publicAddress(InetAddress.getByName("fc00::1")))
        assertFalse(LocalBrowserMode.publicAddress(InetAddress.getByName("100.64.0.1")))
        assertTrue(LocalBrowserMode.publicAddress(InetAddress.getByName("8.8.8.8")))
    }

    @Test fun proxyCannotForwardMismatchedHostOrAmbiguousBody() {
        fun parse(headers: String, requestLine: String = "GET http://example.org/path HTTP/1.1") =
            BrowserProxyRequest.parse("$requestLine\r\n$headers\r\n\r\n".toByteArray())
        assertNull(parse("Host: localhost"))
        assertNull(parse("Host: example.org\r\nContent-Length: 1\r\nContent-Length: 2"))
        assertNull(parse("Host: example.org\r\nTransfer-Encoding: chunked"))
        assertNull(parse("Host: example.org:22", "CONNECT example.org:22 HTTP/1.1"))
        assertNull(parse("Host: example.org", "GET http://user@example.org/path HTTP/1.1"))
        val request = parse("Host: example.org\r\nProxy-Authorization: secret\r\nConnection: X-Hop\r\nX-Hop: must-not-forward")!!
        val rewritten = String(request.header(absolute = false))
        assertTrue(rewritten.startsWith("GET /path HTTP/1.1\r\nHost: example.org\r\n"))
        assertFalse(rewritten.contains("secret"))
        assertFalse(rewritten.contains("X-Hop"))
    }

    @Test fun engineUnavailableAndWrongNetworksFailClosed() {
        LocalBrowserGateway(LocalBrowserMode.TOR, { 0 }).use { gateway ->
            assertTrue(request(gateway, "CONNECT example.org:443 HTTP/1.1\r\nHost: example.org:443\r\n\r\n").startsWith("HTTP/1.1 502"))
            assertTrue(request(gateway, "GET http://example.i2p/ HTTP/1.1\r\nHost: example.i2p\r\n\r\n").startsWith("HTTP/1.1 403"))
        }
        LocalBrowserGateway(LocalBrowserMode.I2P, { 0 }).use { gateway ->
            assertTrue(request(gateway, "CONNECT example.org:443 HTTP/1.1\r\nHost: example.org:443\r\n\r\n").startsWith("HTTP/1.1 403"))
        }
    }

    @Test fun i2pForwardsOneHttpRequestWithoutPipelining() {
        val loopback = InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))
        ServerSocket(0, 8, loopback).use { fixture ->
            val observed = java.util.concurrent.CompletableFuture<String>()
            thread(isDaemon = true) {
                fixture.accept().use { conn ->
                    val input = DataInputStream(conn.getInputStream())
                    val head = ms.contour.scope.anon.AnonProxy.readHead(input) ?: error("No request")
                    val body = ByteArray(3).also { input.readFully(it) }
                    observed.complete(String(head) + String(body))
                    conn.getOutputStream().write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK".toByteArray())
                }
            }
            LocalBrowserGateway(LocalBrowserMode.I2P, { fixture.localPort }).use { gateway ->
                val response = request(gateway, "POST http://test.i2p/route HTTP/1.1\r\nHost: test.i2p\r\nContent-Length: 3\r\n\r\nabcGET http://bad.example/ HTTP/1.1\r\n\r\n")
                assertTrue(response.endsWith("OK"))
                val forwarded = observed.get(3, TimeUnit.SECONDS)
                assertTrue(forwarded.startsWith("POST http://test.i2p/route HTTP/1.1"))
                assertTrue(forwarded.endsWith("abc"))
                assertFalse(forwarded.contains("bad.example"))
            }
        }
    }

    @Test fun torPassesDomainToSocksWithoutSystemDns() {
        val loopback = InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))
        ServerSocket(0, 8, loopback).use { fixture ->
            val observed = java.util.concurrent.CompletableFuture<Pair<String, Int>>()
            thread(isDaemon = true) {
                fixture.accept().use { conn ->
                    val input = DataInputStream(conn.getInputStream())
                    val output = conn.getOutputStream()
                    val greeting = ByteArray(3).also { input.readFully(it) }
                    assertArrayEquals(byteArrayOf(5, 1, 0), greeting)
                    output.write(byteArrayOf(5, 0))
                    val header = ByteArray(4).also { input.readFully(it) }
                    assertArrayEquals(byteArrayOf(5, 1, 0, 3), header)
                    val host = ByteArray(input.readUnsignedByte()).also { input.readFully(it) }
                    val port = input.readUnsignedShort()
                    observed.complete(String(host, Charsets.US_ASCII) to port)
                    output.write(byteArrayOf(5, 0, 0, 1, 0, 0, 0, 0, 0, 0))
                    output.write("tunnel".toByteArray())
                }
            }
            LocalBrowserGateway(LocalBrowserMode.TOR, { fixture.localPort }).use { gateway ->
                val response = request(gateway, "CONNECT only-inside-tor.onion:443 HTTP/1.1\r\nHost: only-inside-tor.onion:443\r\n\r\n")
                assertTrue(response.endsWith("tunnel"))
                assertEquals("only-inside-tor.onion" to 443, observed.get(3, TimeUnit.SECONDS))
            }
        }
    }

    private fun request(gateway: LocalBrowserGateway, raw: String): String =
        Socket("127.0.0.1", gateway.port).use { conn ->
            conn.soTimeout = 4000
            conn.getOutputStream().also { it.write(raw.toByteArray()); it.flush() }
            conn.getInputStream().readBytes().toString(Charsets.UTF_8)
        }
}
