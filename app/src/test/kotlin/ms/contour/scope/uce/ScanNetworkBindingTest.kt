package ms.contour.scope.uce

import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketAddress
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test

class ScanNetworkBindingTest {
    @Test fun dialerUsesInjectedAddressAndSocket() {
        var called: SocketAddress? = null
        val fixed = InetAddress.getByName("11.2.3.4")
        val fake = object : Socket() {
            override fun connect(endpoint: SocketAddress?, timeout: Int) { called = endpoint }
            override fun setSoTimeout(timeout: Int) {}
        }
        val d = ProxyDialer({ arrayOf(fixed) }, { fake })
        assertSame(fake, d.connect("example.com", 443, 1000))
        assertEquals(InetSocketAddress(fixed,443), called)
    }
    @Test fun disappearedNetworkDoesNotPenalizeServer() = runBlocking {
        val p = ProxyValidator(TargetManager(), { 1000 }, { "" }, resolver = { error("must not resolve") }, networkAvailable = { false })
        val s = requireNotNull(LinkParser.parse("http://11.2.3.4:8080", "test", false))
        assertEquals(Outcome.INCONCLUSIVE, p.check(s).outcome)
        assertEquals(Outcome.INCONCLUSIVE, p.precheck(s)?.outcome)
    }
}
