package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiEvidenceTest {
    private val website = "www.youtube.com"
    private val api = "youtubei.googleapis.com"
    private val cdn = DpiSites.youtubeMediaEdges.first()
    private val cdn2 = DpiSites.youtubeMediaEdges.last()
    private val control = "www.wikipedia.org"
    private fun ok(host: String) = DpiProbe.Result(host, true, 50, 4096, "HTTP 200", ProbeStage.OK, 200)
    private fun refusal(host: String) = DpiProbe.Result(host, false, 50, 0, "HTTP 404", ProbeStage.HTTP_STATUS, 404)
    private fun failure(host: String) = DpiProbe.Result(host, false, 50, 0, "TLS failure", ProbeStage.TLS)
    private val targets = listOf(website, api, cdn, cdn2)
    private val baseline = setOf(api)

    @Test fun siteRefusalAndRedirectAreNotYoutubeContent() {
        assertFalse(DpiEvidence.meetsCriterion(refusal(website)))
        assertFalse(DpiEvidence.meetsCriterion(DpiProbe.Result(website, true, 50, 0, "redirect", ProbeStage.OK, 302)))
        assertFalse(DpiEvidence.meetsCriterion(DpiProbe.Result(website, true, 50, 0, "empty page", ProbeStage.OK, 200)))
        assertTrue(DpiEvidence.meetsCriterion(ok(website)))
        // API/CDN root denial verifies transport ONLY.
        assertTrue(DpiEvidence.meetsCriterion(refusal(api)))
        assertTrue(DpiEvidence.meetsCriterion(refusal(cdn)))
        assertFalse(DpiEvidence.meetsCriterion(failure(cdn)))
    }

    @Test fun noPartialOrUnrepeatableStrategyCanQualify() {
        val partial = listOf(failure(website), refusal(api), refusal(cdn), failure(cdn2), ok(control))
        assertFalse(DpiEvidence.assess(targets, listOf(control), baseline, listOf(partial, partial), true).qualified)
        val good = listOf(ok(website), refusal(api), refusal(cdn), failure(cdn2), ok(control))
        val noMedia = listOf(ok(website), refusal(api), failure(cdn), failure(cdn2), ok(control))
        assertFalse(DpiEvidence.assess(targets, listOf(control), baseline, listOf(good), true).qualified)
        assertFalse(DpiEvidence.assess(targets, listOf(control), baseline, listOf(good, noMedia), true).qualified)
        assertFalse(DpiEvidence.assess(targets, listOf(control), baseline, listOf(good, good), false).qualified)
        val result = DpiEvidence.assess(targets, listOf(control), baseline, listOf(good, good), true)
        assertTrue(result.qualified)
        assertTrue(result.websiteOk)
        assertTrue(result.mediaOk)
        assertEquals(setOf(website, api, cdn), result.passed)
    }

    @Test fun refusesBrokenPreviouslyReachableOrControl() {
        val good = listOf(ok(website), refusal(api), refusal(cdn), failure(cdn2), ok(control))
        val previous = "i.ytimg.com"
        val withPrevious = targets + previous
        assertFalse(DpiEvidence.assess(withPrevious, listOf(control), setOf(api, previous), listOf(good + failure(previous), good + failure(previous)), true).qualified)
        // A rotating regional edge can change, provided another edge really responded.
        assertTrue(DpiEvidence.assess(targets, listOf(control), setOf(api, cdn2), listOf(good, good), true).qualified)
        val badControl = good.map { if(it.host == control) failure(control) else it }
        assertFalse(DpiEvidence.assess(targets, listOf(control), baseline, listOf(good, badControl), true).qualified)
    }

    @Test fun quickSelectionCoversWebsiteApiAndActualMediaEdge() {
        val sites = DpiSites.domainsOf(listOf("youtube"))
        val selected = DpiEvidence.quickSites(sites.reversed(), 6)
        assertTrue(website in selected)
        assertTrue(api in selected)
        assertTrue(selected.any(DpiEvidence::isMediaEdge))
        assertEquals(6, selected.size)
        assertEquals(selected.size, selected.distinct().size)
    }

    @Test fun tunnelCountersRejectMissingMalformedOrNegative() {
        assertNull(DpiTunnelCounters.fromHev(null))
        assertNull(DpiTunnelCounters.fromHev(longArrayOf(1, 2)))
        assertNull(DpiTunnelCounters.fromHev(longArrayOf(1, 2, -1, 4)))
        assertEquals(DpiTunnelCounters(12, 340, 23, 5600), DpiTunnelCounters.fromHev(longArrayOf(12, 340, 23, 5600)))
    }

    @Test fun configIdentityMatchesRuntimeOptionsAndLegacyDns() {
        val c = DpiConfig()
        assertEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(line = "-s2")))
        assertNotEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(hostsOnly = true, hosts = "youtube.com")))
        assertNotEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(mode = "vpn_all")))
        assertNotEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(sni = "example.com")))
        assertNotEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(dnsAuto = false)))
        assertNotEquals(DpiEvidence.configKey(c), DpiEvidence.configKey(c.copy(tcpFallback = true)))
        assertFalse(c.copy(tcpFallback = true).args().contains("--contour-block-udp443"))
        assertTrue(c.copy(mode = "vpn_only", tcpFallback = true).args().contains("--contour-block-udp443"))
        assertFalse(c.copy(mode = "vpn_only", line = "--contour-block-udp443", tcpFallback = false).args().contains("--contour-block-udp443"))
        assertTrue(DpiStore.defaultDnsAuto(null))
        assertTrue(DpiStore.defaultDnsAuto("1.1.1.1"))
        assertFalse(DpiStore.defaultDnsAuto("8.8.8.8"))
    }

    @Test fun healthStampNeverSurvivesRestartOrNetworkHandoffEvenWithSamePort() {
        val stamp = DpiEvidence.Stamp(9,1080,"-s1","network-wifi","config-a")
        assertTrue(stamp.matches(stamp.copy()))
        assertFalse(stamp.matches(stamp.copy(epoch=10)))
        assertFalse(stamp.matches(stamp.copy(network="network-cellular")))
        assertFalse(stamp.matches(stamp.copy(port=1081)))
        assertFalse(stamp.matches(stamp.copy(line="-s2")))
        assertFalse(stamp.matches(stamp.copy(configKey="config-b")))
        assertFalse(stamp.copy(network="").matches(stamp.copy(network="")))
        assertFalse(stamp.matches(null))
    }

    @Test fun localEngineReloadDoesNotClaimChangedVpnInterface() {
        val applied = DpiConfig(mode="vpn_only",apps=setOf("one"),port=1081,dns="8.8.8.8",dnsAuto=false,ipv6=false,line="-s1")
        val draft = applied.copy(mode="vpn_all",apps=setOf("two"),port=1082,dns="1.1.1.1",dnsAuto=true,ipv6=true,line="-s2",tcpFallback=true)
        val reloaded = DpiEvidence.reloadedSettings(applied,draft)
        assertEquals(applied.copy(line="-s2",tcpFallback=true),reloaded)
        assertTrue(DpiEvidence.interfaceChangePending(reloaded,draft))
        assertFalse(DpiEvidence.interfaceChangePending(applied,applied.copy(line="-s2",tcpFallback=true)))
        assertTrue(reloaded.args().contains("--contour-block-udp443"))
        assertNotEquals(DpiEvidence.configKey(reloaded),DpiEvidence.configKey(draft))
    }

}
