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

    @Test fun turnedOffRoutesDoNotStartAfterBoot() {
        AppRouteAutostart.set(context, false)
        AppRouteAutostart.resume(context)
        assertFalse(AppRouteService.active)
    }
}
