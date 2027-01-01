package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class AppRouteDnsTrafficTest {
    @Test fun distinctProvidersAndDirectionsAccumulateWithoutMixing() {
        val providers = listOf(
            AppSmartDnsRuntime("https://a.example/dns-query", AppSmartDns("a", listOf("a.example"))),
            AppSmartDnsRuntime("https://b.example/dns-query", AppSmartDns("b", listOf("b.example"))))
        val data = mapOf(
            ("app-smart-dns-direct" to "uplink") to 10L,
            ("app-smart-dns-direct" to "downlink") to 20L,
            ("app-smart-dns-direct-1" to "uplink") to 0L,
            ("app-smart-dns-direct-1" to "downlink") to 0L)
        val first = AppRouteDnsTraffic.merge(emptyMap(), AppRouteDnsTraffic.read(providers) { tag, dir -> data.getValue(tag to dir) })
        assertEquals(DnsTransfer(10, 20, true), first["a"])
        assertEquals(DnsTransfer(), first["b"])
        val second = AppRouteDnsTraffic.merge(first, mapOf("a" to (0L to 0L), "b" to (30L to 40L)))
        assertEquals(DnsTransfer(10,20,false),second["a"])
        assertEquals(DnsTransfer(30,40,true),second["b"])
        assertEquals(setOf("b"), AppRouteDnsTraffic.merge(second, mapOf("b" to (0L to 0L))).keys)
    }
}
