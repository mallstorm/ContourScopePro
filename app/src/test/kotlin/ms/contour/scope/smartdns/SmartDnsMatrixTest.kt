package ms.contour.scope.smartdns

import ms.contour.scope.diagnostics.*
import org.junit.Assert.*
import org.junit.Test

class SmartDnsMatrixTest {
    private val p = DnsProfile("p", "Provider", "https://example.com/dns-query", "example.com")
    @Test fun doqIsSeparateAndOnlyDocumented() {
        val dns = p.copy(doq = "dns.dns-ai.ru")
        val attempts = SmartDnsMatrix.attempts(listOf(dns))
        assertEquals(listOf("DoH", "DoT", "DoQ"), attempts.map { it.transport })
        assertEquals("dns.dns-ai.ru", attempts.last().resolver.doq)
        assertNull(attempts.first().resolver.doq)
        assertNull(attempts.last().resolver.doh)
        assertNull(attempts.last().resolver.dot)
        assertNull(SmartDnsClient.documentedDoq("unknown", "https://example.com/dns-query"))
        assertEquals("dns.dns-ai.ru", SmartDnsClient.documentedDoq("dns-ai", "https://dns.dns-ai.ru/dns-query"))
        assertNull(SmartDnsClient.documentedDoq("dns-ai", "https://evil.example/dns-query"))
    }

    private fun host(code: Int?, ms: Long): DnsMatrixHost {
        val target = requireNotNull(ProbeTarget.parse("example.com"))
        val dns = ProbeStep(Stage.DNS, Reading.OK, ms)
        val path = AddressProbe("1.2.3.4", false, listOf(ProbeStep(Stage.HTTP, Reading.OK, 100, http = code)))
        return DnsMatrixHost("Service", HostProbe(target, dns, listOf(path), 0), "")
    }
    @Test fun allTransportsAndDiagnosticProfilesAreMeasured() {
        val attempts = SmartDnsMatrix.attempts(listOf(p, p.copy(id = "off", doh = null, diagnosticOnly = true)))
        assertEquals(listOf("p:DoH", "p:DoT", "off:DoT"), attempts.map { it.key })
        assertNull(attempts[0].resolver.dot)
        assertNull(attempts[1].resolver.doh)
        assertTrue(attempts[2].original.diagnosticOnly)
    }
    @Test fun rankingDoesNotConfuseDenialOrRedirectWithAccess() {
        val a = SmartDnsMatrix.attempts(listOf(p)).first()
        val success = DnsMatrixRow(a, "OK", 100, listOf(host(200, 80)), true, 1)
        val denied = DnsMatrixRow(a.copy(transport = "denied"), "OK", 5, listOf(host(403, 5)), true, 1)
        val redirect = DnsMatrixRow(a.copy(transport = "redirect"), "OK", 5, listOf(host(302, 5)), true, 1)
        val fast = success.copy(attempt = a.copy(transport = "fast"), hosts = listOf(host(200, 10)))
        val failed = DnsMatrixRow(a.copy(transport = "failed"), "timeout", 1, emptyList(), false, 1)
        assertEquals(0, denied.reachable)
        assertEquals(1, denied.responded)
        assertEquals(0, redirect.reachable)
        assertEquals(listOf(fast, success), SmartDnsMatrix.rank(listOf(failed, success, denied, redirect, fast)).take(2))
        assertEquals(failed, SmartDnsMatrix.rank(listOf(failed, denied)).last())
    }
    @Test fun userSelectionPersistsAcrossRegistryDefaultChanges() {
        val remote = DnsCatalog(listOf(p), "now", "remote", listOf(p, p.copy(id = "off", diagnosticOnly = true)))
        val selected = DnsAvailability.overlay(remote, setOf("off"), setOf("p"))
        assertEquals(listOf("off"), selected.providers.map { it.id })
        assertEquals(setOf("p", "off"), selected.diagnostics.map { it.id }.toSet())
    }
    @Test fun failedDnsIsDisabledOnlyAfterFullScanWithHealthyControl() {
        val bad = DnsHealth("bad", listOf("DoH" to SmartDnsPreflight.Result(false, "timeout")))
        val partial = DnsHealth("partial", bad.checks + ("DoT" to SmartDnsPreflight.Result(true, "ok")))
        assertTrue(DnsAvailability.toDisable(listOf(bad, partial), false, true).isEmpty())
        assertTrue(DnsAvailability.toDisable(listOf(bad, partial), true, false).isEmpty())
        assertEquals(setOf("bad"), DnsAvailability.toDisable(listOf(bad, partial), true, true))
    }
}
