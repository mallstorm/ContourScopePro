package ms.contour.scope.site

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.assertNull
import org.junit.Test

class SitePageStatusTest {
    @Test fun responseIsNotTheSameAsPageAvailability() {
        assertTrue(SitePageStatus.from(200).available)
        assertTrue(SitePageStatus.from(204).available)
        assertEquals(SitePageStatus.REDIRECT, SitePageStatus.from(302))
        assertEquals(SitePageStatus.ACCESS_DENIED, SitePageStatus.from(403))
        assertEquals(SitePageStatus.NOT_FOUND, SitePageStatus.from(404))
        assertEquals(SitePageStatus.RATE_LIMITED, SitePageStatus.from(429))
        assertEquals(SitePageStatus.SERVER_ERROR, SitePageStatus.from(503))
        assertEquals(SitePageStatus.NO_HTTP, SitePageStatus.from(0))
        assertFalse(SitePageStatus.from(403).available)
    }

    @Test fun historicalSuccessFlagDoesNotHideHttpError() {
        assertEquals(SitePageStatus.NOT_FOUND, SiteMonitor.Entry(100, true, 404, 42, -1).pageStatus)
    }

    @Test fun exactCodeAndLiteralMarkerAreIndependentRequirements() {
        val rule = SiteMonitorRule.parse("200", "ready.*")!!
        assertEquals(SitePageStatus.SUCCESS, rule.evaluate(200, "status: ready.*", true))
        assertEquals(SitePageStatus.MARKER_NOT_FOUND, rule.evaluate(200, "status: READY.*", true))
        assertEquals(SitePageStatus.MARKER_NOT_FOUND, rule.evaluate(200, "status: ready-host1", true))
        assertEquals(SitePageStatus.NO_CONTENT, rule.evaluate(200, "", false))
        assertEquals(SitePageStatus.UNEXPECTED_CODE, rule.evaluate(204, "", false))
        assertEquals(SitePageStatus.ACCESS_DENIED, rule.evaluate(403, "ready.*", true))
        assertEquals(SitePageStatus.NO_HTTP, rule.evaluate(0, "", false))
        assertEquals(SitePageStatus.SUCCESS, SiteMonitorRule.parse("", "")!!.evaluate(204, "", false))
    }

    @Test fun invalidSettingsAreRejected() {
        for (code in listOf("099", "300", "0200", "+204", "20x", "٢٠٠")) {
            assertNull(code, SiteMonitorRule.parse(code, ""))
        }
        assertNull(SiteMonitorRule.parse("", "bad\nmarker"))
        assertNull(SiteMonitorRule.parse("", "x".repeat(161)))
        assertEquals(SiteMonitorRule(204, "marker"), SiteMonitorRule.parse(" 204 ", "  marker  "))
    }
}
