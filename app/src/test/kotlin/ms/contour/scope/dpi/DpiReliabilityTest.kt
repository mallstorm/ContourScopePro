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
        val bodyError = DpiProbe.Result("example.org", false, 100, 100, "обрыв", ProbeStage.BODY)
        assertTrue(bodyError.transportFailed)
    }

    @Test fun onlyCurrentCompletedFullResultMayAutoApply() {
        val good = StrategyScore("good", 2, 3, 100, true, true)
        val quick = StrategyScore("quick", 3, 3, 10, true, false)
        val broken = StrategyScore("broken", 3, 3, 10, false, true)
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
