package ms.contour.scope.dpi

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class DpiAutostartTest {
    private val context get() = ApplicationProvider.getApplicationContext<Application>()

    @Test fun lastExplicitActionSurvivesStaleSettingsAndRestart() {
        assertFalse(DpiStore.autostart(context))
        val stale = DpiStore.load(context)
        DpiStore.setAutostart(context, true)
        DpiStore.save(context, stale.copy(line = "-s2"))
        assertTrue(DpiStore.load(context).autostart)
        val oldEnabled = DpiStore.load(context)
        DpiStore.setAutostart(context, false)
        DpiStore.save(context, oldEnabled.copy(line = "-s3"))
        assertFalse(DpiStore.load(context).autostart)
    }

    @Test fun bootPlansAllowProxyAndRoutesButNeverTwoVpns() {
        assertEquals(DpiAutostart.Plan(true, true, false), DpiAutostart.plan(true, false, true, true))
        assertEquals(DpiAutostart.Plan(false, true, false), DpiAutostart.plan(false, false, true, true))
        assertEquals(DpiAutostart.Plan(true, false, false), DpiAutostart.plan(true, false, true, false))
        assertEquals(DpiAutostart.Plan(false, true, false), DpiAutostart.plan(true, true, true, true))
        assertEquals(DpiAutostart.Plan(false, false, true), DpiAutostart.plan(true, true, false, true))
        assertEquals(DpiAutostart.Plan(false, false, false), DpiAutostart.plan(true, true, false, false))
        assertEquals(DpiAutostart.Plan(false, false, false), DpiAutostart.plan(false, false, false, true))
    }

    @Test fun actualProxyPortIsReusedOnlyForSameRequestedPort() {
        assertEquals(1080, DpiStore.preferredProxyPort(context, 1080))
        DpiStore.rememberProxyPort(context, 1080, 23456)
        assertEquals(23456, DpiStore.preferredProxyPort(context, 1080))
        assertEquals(1081, DpiStore.preferredProxyPort(context, 1081))
    }

    @Test fun notificationStopAlsoClearsRestoreFlag() {
        val service = org.robolectric.Robolectric.buildService(DpiService::class.java).create().get()
        DpiStore.setAutostart(service, true)
        assertEquals(android.app.Service.START_NOT_STICKY,
            service.onStartCommand(android.content.Intent(DpiService.ACTION_STOP), 0, 1))
        assertFalse(DpiStore.autostart(service))
    }

    @Test fun stoppingDpiDoesNotRestoreWithRoutesStillWanted() {
        DpiStore.setAutostart(context, true)
        ms.contour.scope.uce.AppRouteAutostart.set(context, true)
        DpiStore.setAutostart(context, false)
        val p = DpiAutostart.plan(DpiStore.autostart(context), false,
            ms.contour.scope.uce.AppRouteAutostart.wanted(context), true)
        assertFalse(p.proxy)
        assertTrue(p.routes)
        assertFalse(DpiAutostart.awaitProxy(context, 1080, 0))
    }
}
