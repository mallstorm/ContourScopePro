package ms.contour.scope.uce

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class AppRouteAutostartTest {
    private val context get() = ApplicationProvider.getApplicationContext<Application>()

    @Test fun markIsOffByDefaultAndFollowsStartAndStop() {
        assertFalse(AppRouteAutostart.wanted(context))
        AppRouteAutostart.set(context, true)
        assertTrue(AppRouteAutostart.wanted(context))
        AppRouteAutostart.set(context, false)
        assertFalse(AppRouteAutostart.wanted(context))
    }

    @Test fun resumesOnlyWhenWantedAndVpnConsentIsGranted() {
        assertTrue(AppRouteAutostart.shouldResume(wanted = true, consentGranted = true))
        assertFalse(AppRouteAutostart.shouldResume(wanted = true, consentGranted = false))
        assertFalse(AppRouteAutostart.shouldResume(wanted = false, consentGranted = true))
    }

    @Test fun temporaryNetworkFailureRetainsWantedAndWaitsForNetwork() {
        AppRouteAutostart.set(context, true)
        assertEquals(15L, AppRouteAutostart.retryDelaySeconds(true, true, true, false, 100))
        assertEquals(2L, AppRouteAutostart.retryDelaySeconds(true, true, true, true, 0))
        assertEquals(60L, AppRouteAutostart.retryDelaySeconds(true, true, true, true, 5))
        assertNull(AppRouteAutostart.retryDelaySeconds(true, true, true, true, 6))
        assertTrue(AppRouteAutostart.wanted(context))
    }

    @Test fun retryCannotRestartAfterManualStopRevocationOrNewSession() {
        assertNull(AppRouteAutostart.retryDelaySeconds(false, true, true, false, 0))
        assertNull(AppRouteAutostart.retryDelaySeconds(true, false, true, true, 0))
        assertNull(AppRouteAutostart.retryDelaySeconds(true, true, false, true, 0))
        AppRouteAutostart.set(context, false)
        assertFalse(ms.contour.scope.vpn.session.VpnSessionManager.startAppRoutes(context,
            ms.contour.scope.vpn.session.VpnOrigin.AUTOMATIC))
    }

    @Test fun turnedOffRoutesDoNotStartAfterBoot() {
        AppRouteAutostart.set(context, false)
        AppRouteAutostart.resume(context)
        assertFalse(AppRouteService.active)
    }
}
