package ms.contour.scope.anon

import android.content.Intent
import android.view.ViewGroup
import android.view.WindowManager
import ms.contour.scope.anon.browser.I2pBrowserActivity
import ms.contour.scope.anon.browser.TorBrowserActivity
import ms.contour.scope.anon.browser.WebBrowserActivity
import org.robolectric.Robolectric
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33], application = android.app.Application::class)
class PrivateBrowserWidgetTest {
    @Test fun individualRoutesHavePrivateExplicitTargetsWithoutSiteData() {
        val app = RuntimeEnvironment.getApplication()
        val routes = mapOf(
            PrivateBrowserWidget.WEB to "WebBrowserActivity",
            PrivateBrowserWidget.TOR to "TorBrowserActivity",
            PrivateBrowserWidget.I2P to "I2pBrowserActivity",
        )
        for ((route, activity) in routes) {
            val launch = PrivateBrowserWidget.intent(app, route)
            assertEquals(app.packageName, launch.component?.packageName)
            assertEquals("ms.contour.scope.anon.browser.$activity", launch.component?.className)
            assertTrue(launch.flags and Intent.FLAG_ACTIVITY_NEW_TASK != 0)
            assertNull(launch.data)
            assertNull(launch.extras)
        }
    }

    @Test fun homeIconOpensTheFullBrowserDirectlyWithoutAUrl() {
        val app = RuntimeEnvironment.getApplication()
        val entry = PrivateBrowserWidget.entryIntent(app)
        assertEquals(Intent.ACTION_VIEW, entry.action)
        assertEquals(WebBrowserActivity::class.java.name, entry.component?.className)
        assertNull(entry.data)
        assertNull(entry.extras)
    }

    @Test fun browserWindowsSurviveColdStartAndKeepPrivateModesSecure() {
        listOf(WebBrowserActivity::class.java, TorBrowserActivity::class.java, I2pBrowserActivity::class.java).forEach { type ->
            Robolectric.buildActivity(type).use { controller ->
                val browser = controller.setup().get()
                val content = browser.findViewById<ViewGroup>(android.R.id.content)
                assertEquals(1, content.childCount)
                val secure = browser.window.attributes.flags and WindowManager.LayoutParams.FLAG_SECURE != 0
                assertEquals(type != WebBrowserActivity::class.java, secure)
            }
        }
    }
}
