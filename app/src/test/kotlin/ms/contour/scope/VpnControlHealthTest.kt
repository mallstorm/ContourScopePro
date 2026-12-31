package ms.contour.scope

import android.app.Application
import android.content.Context
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28], application=Application::class)
class VpnControlHealthTest {
    @Test fun newStartFailureAndDifferentProfileCannotReuseOldReceipt() {
        val app=RuntimeEnvironment.getApplication()
        val prefs=app.getSharedPreferences(HostsVpnService.PREFS,Context.MODE_PRIVATE)
        prefs.edit().clear().apply()
        fun active(profile:String){prefs.edit().putString(HostsVpnService.KEY_STATE,HostsVpnService.STATE_ACTIVE).putString("profileId",profile).apply()}
        active("germany")
        VpnControlHealth.verified(app,"germany",50)
        assertEquals(VpnControlHealth.VERIFIED,VpnControlHealth.read(prefs))
        active("austria")
        assertEquals(VpnControlHealth.NONE,VpnControlHealth.read(prefs))
        VpnControlHealth.reset(app,VpnControlHealth.PENDING)
        active("germany")
        assertEquals(VpnControlHealth.PENDING,VpnControlHealth.read(prefs))
        assertFalse(prefs.contains("uceVerifiedId"))
        VpnControlHealth.reset(app,VpnControlHealth.FAILED)
        assertEquals(VpnControlHealth.FAILED,VpnControlHealth.read(prefs))
        VpnControlHealth.verified(app,"germany",40)
        prefs.edit().putString(HostsVpnService.KEY_STATE,HostsVpnService.STATE_OFF).apply()
        assertEquals(VpnControlHealth.NONE,VpnControlHealth.read(prefs))
    }
}
