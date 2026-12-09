package ms.contour.scope.site

import android.app.Application
import android.content.Context
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(application = Application::class, sdk = [28])
class SiteMonitorHistoryTest {
    @Test fun rulePersistsPerTargetAndOldResultsKeepOriginalVerdicts() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        val target = "https://example.test"
        val prefs = context.getSharedPreferences("site_monitor", Context.MODE_PRIVATE)
        prefs.edit().putString("hist:$target", """[{"t":1,"up":true,"c":403,"ms":3,"d":-1}]""").commit()
        val rule = SiteMonitorRule(201, "private marker")
        SiteMonitor.setRule(context, target, rule)
        assertEquals(rule, SiteMonitor.rule(context, target))
        assertEquals(SiteMonitorRule(), SiteMonitor.rule(context, "$target/other"))

        SiteMonitor.record(context, target, SiteMonitor.Entry(2, false, 200, 4, -1,
            SitePageStatus.UNEXPECTED_CODE.name, rule.expectedCode))
        SiteMonitor.setRule(context, target, SiteMonitorRule(200))

        val history = SiteMonitor.history(context, target)
        assertEquals(listOf(SitePageStatus.UNEXPECTED_CODE, SitePageStatus.ACCESS_DENIED), history.map { it.pageStatus })
        assertEquals("Ожидался HTTP 201", history.first().statusLabel)
        assertFalse(prefs.getString("hist:$target", "")!!.contains("private marker"))
    }
}
