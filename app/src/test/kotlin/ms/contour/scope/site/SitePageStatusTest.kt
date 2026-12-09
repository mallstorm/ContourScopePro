package ms.contour.scope.site

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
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
}
