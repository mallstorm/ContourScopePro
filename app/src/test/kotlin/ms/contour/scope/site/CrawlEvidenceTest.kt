package ms.contour.scope.site

import android.app.Application
import ms.contour.scope.CrawlerEngine
import ms.contour.scope.Models
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class CrawlEvidenceTest {
    @Test fun boundedEndReasonsAndSavedEvidence() {
        assertEquals("CANCELLED", CrawlerEngine.stopReason(true, 3))
        assertEquals("PAGE_LIMIT", CrawlerEngine.stopReason(false, 3))
        assertEquals("QUEUE_EXHAUSTED", CrawlerEngine.stopReason(false, 0))
        val c = CrawlerEngine.Config().apply { maxPages=200; maxDepth=19; normalize() }
        assertEquals(100, c.maxPages); assertEquals(5, c.maxDepth)
        val source = Models.AuditResult().apply {
            fullCrawl=true
            crawlStopReason="PAGE_LIMIT"
            crawlPageLimit=c.maxPages
            crawlDepthLimit=c.maxDepth
            crawlPendingCount=21
            crawlDepthSkippedCount=5
            crawlFetchErrorCount=2
        }
        val restored=Models.AuditResult.fromJson(source.toJson())
        assertEquals("PAGE_LIMIT", restored.crawlStopReason)
        assertEquals(100, restored.crawlPageLimit); assertEquals(5,restored.crawlDepthLimit)
        assertEquals(21, restored.crawlPendingCount); assertEquals(5,restored.crawlDepthSkippedCount)
        assertEquals(2, restored.crawlFetchErrorCount)
        assertEquals("", Models.AuditResult.fromJson(JSONObject()).crawlStopReason)
    }
}
