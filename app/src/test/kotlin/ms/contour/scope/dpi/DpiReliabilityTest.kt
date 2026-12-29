package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiReliabilityTest {
    @Test fun httpDenialsAreNotSuccessfulContent() {
        for (code in listOf(403, 404, 429, 451, 500, 503)) {
            val result = DpiProbe.assessHttp(code, 100, 100, 65536, false)
            assertEquals(ProbeStage.HTTP_STATUS, result.first)
            val denied = DpiProbe.Result("example.org", false, 100, 100, result.second, result.first, code)
            assertTrue(denied.httpReachable)
            assertFalse(denied.transportFailed)
            assertFalse(denied.ok)
        }
        assertEquals(ProbeStage.RESPONSE, DpiProbe.assessHttp(100, 0, -1, 65536, false).first)
        assertEquals(ProbeStage.RESPONSE, DpiProbe.assessHttp(0, 0, -1, 65536, false).first)
    }

    @Test fun fullBodyAndTimeoutAreHonest() {
        assertEquals(ProbeStage.OK, DpiProbe.assessHttp(200, 65536, 100000, 65536, false).first)
        assertEquals(ProbeStage.BODY, DpiProbe.assessHttp(200, 32000, 65000, 65536, false).first)
        assertEquals(ProbeStage.BODY, DpiProbe.assessHttp(200, 1024, -1, 65536, true).first)
        assertEquals(ProbeStage.OK, DpiProbe.assessHttp(204, 0, 0, 65536, false).first)
        assertEquals(ProbeStage.HTTP_STATUS, DpiProbe.assessHttp(200, 0, -1, 65536, false).first)
        val bodyError = DpiProbe.Result("example.org", false, 100, 100, "обрыв", ProbeStage.BODY)
        assertTrue(bodyError.transportFailed)
    }

    @Test fun fullComparisonIncludesHealthySitesButNotHttpDenials() {
        val sites = listOf("ok.test", "blocked.test", "denied.test", "dns.test")
        val fixed = listOf(
            DpiProbe.Result("ok.test", true, 100, 500, "HTTP 200", ProbeStage.OK, 200),
            DpiProbe.Result("blocked.test", false, 200, 0, "timeout", ProbeStage.CONNECT),
            DpiProbe.Result("denied.test", false, 50, 0, "HTTP 403", ProbeStage.HTTP_STATUS, 403),
        )
        assertEquals(listOf("blocked.test"), DpiScoring.comparisonTargets(sites, fixed, false))
        assertEquals(listOf("ok.test", "blocked.test"), DpiScoring.comparisonTargets(sites, fixed, true))
        assertEquals(listOf("ok.test"), DpiScoring.comparisonTargets(sites, fixed.take(1), true))
        assertTrue(DpiScoring.comparisonTargets(sites, fixed.take(1), false).isEmpty())
    }

    @Test fun onlyCurrentCompletedFullResultMayAutoApply() {
        val good = StrategyScore("good", 3, 3, 100, true, true, qualified = true, rounds = 2)
        val quick = StrategyScore("quick", 3, 3, 10, true, false, qualified = false, rounds = 1)
        val broken = StrategyScore("broken", 3, 3, 10, false, true, qualified = false, rounds = 2)
        val scores = listOf(good, quick, broken)
        val finished = SearchProgress(finished = true, verified = true, network = "wifi")
        assertEquals(good, DpiScoring.bestForAuto(finished, "wifi", false, scores))
        assertNull(DpiScoring.bestForAuto(finished, "mobile", false, scores))
        assertNull(DpiScoring.bestForAuto(finished, "wifi", true, scores))
        assertNull(DpiScoring.bestForAuto(finished.copy(verified = false), "wifi", false, scores))
        assertNull(DpiScoring.bestForAuto(finished.copy(running = true), "wifi", false, scores))
        assertNull(DpiScoring.bestForAuto(finished, "wifi", false, listOf(quick, broken)))
    }
}
