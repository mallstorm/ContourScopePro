package ms.contour.scope.anon

import android.content.Intent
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
    @Test fun widgetOpensTheThreeLocalProfilesWithoutPriorSiteData() {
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
}
