package ms.contour.scope.smartdns

import java.net.InetAddress
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33])
class DoqDiagnosticTest {
    @Test fun onlyQuicUpstreamAndDnsLoopback() {
        val c = DoqDiagnostic.config("dns.dns-ai.ru", InetAddress.getByName("1.1.1.1"), 18001)
        val dns = c.getJSONObject("dns")
        val servers = dns.getJSONArray("servers")
        assertEquals(1, servers.length())
        val server = servers.getJSONObject(0)
        assertEquals("quic", server.getString("type"))
        assertEquals(853, server.getInt("server_port"))
        assertEquals("1.1.1.1", server.getString("server"))
        assertEquals("dns.dns-ai.ru", server.getJSONObject("tls").getString("server_name"))
        assertFalse(server.getJSONObject("tls").getBoolean("insecure"))
        val inbound = c.getJSONArray("inbounds").getJSONObject(0)
        assertEquals("127.0.0.1", inbound.getString("listen"))
        assertEquals("tcp", inbound.getString("network"))
        assertEquals("hijack-dns", c.getJSONObject("route").getJSONArray("rules").getJSONObject(0).getString("action"))
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsPrivateUpstream() {
        DoqDiagnostic.config("dns.dns-ai.ru", InetAddress.getByName("127.0.0.1"), 18001)
    }
}
