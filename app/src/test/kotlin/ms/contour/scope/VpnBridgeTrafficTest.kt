package ms.contour.scope

import android.app.Application
import android.content.Context
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class VpnBridgeTrafficTest {
    private val context = ApplicationProvider.getApplicationContext<Application>()
    private fun active(profile: String, mode: String = HostsVpnService.MODE_XRAY) {
        context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE).edit()
            .putString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_ACTIVE).putBoolean("active", true)
            .putString("mode", mode).putString("profileId", profile).apply()
    }

    @Test fun bridgeRateOwnerEpochAndFreshness() {
        active("profile")
        VpnBridgeTraffic.transition(101, 5, HostsVpnService.MODE_XRAY, "profile", true, 1000)
        try {
            VpnBridgeTraffic.sample(101, 5, longArrayOf(1, 100, 200), 2000)
            assertFalse(VpnBridgeTraffic.readAt(context, 2000).available)
            assertTrue(VpnBridgeTraffic.readAt(context, 2000).totalsAvailable)
            assertEquals(0L, VpnBridgeTraffic.readAt(context, 2000).upBytesSinceSample)
            VpnBridgeTraffic.sample(101, 5, longArrayOf(1, 500, 2200), 4000)
            val r = VpnBridgeTraffic.readAt(context, 4000)
            assertTrue(r.available); assertEquals(200L, r.upBytesPerSecond); assertEquals(1000L, r.downBytesPerSecond)
            assertEquals(3000L, r.connectedForMillis)
            assertEquals(400L,r.upBytesSinceSample); assertEquals(2000L,r.downBytesSinceSample)
            VpnBridgeTraffic.sample(102, 5, longArrayOf(1, 999999, 999999), 6000)
            assertEquals(200L, VpnBridgeTraffic.readAt(context, 6000).upBytesPerSecond)
            // Health state update for same session cannot reset connection duration.
            VpnBridgeTraffic.transition(101, 5, HostsVpnService.MODE_XRAY, "profile", true, 5000)
            assertEquals(5000L, VpnBridgeTraffic.readAt(context, 6000).connectedForMillis)
            // Restart with a new bridge version, even with very large counters, needs a baseline.
            VpnBridgeTraffic.sample(101, 5, longArrayOf(2, 10000, 20000), 6000)
            assertFalse(VpnBridgeTraffic.readAt(context, 6000).available)
            assertEquals(0L,VpnBridgeTraffic.readAt(context, 6000).upBytesSinceSample)
            VpnBridgeTraffic.sample(101, 5, longArrayOf(2, 12000, 24000), 8000)
            assertEquals(1000L, VpnBridgeTraffic.readAt(context, 8000).upBytesPerSecond)
            assertFalse(VpnBridgeTraffic.readAt(context, 20001).available)
            assertFalse(VpnBridgeTraffic.readAt(context, 20001).totalsAvailable)
            // A reset/wrap or stale time interval must not generate an impossible rate.
            VpnBridgeTraffic.sample(101, 5, longArrayOf(2, 1, 1), 21000)
            assertFalse(VpnBridgeTraffic.readAt(context, 21000).available)
            VpnBridgeTraffic.sample(101, 5, longArrayOf(2, 21, 41), 22000)
            assertEquals(40L, VpnBridgeTraffic.readAt(context, 22000).downBytesPerSecond)
            assertEquals(40L, VpnBridgeTraffic.readAt(context, 22000).downBytesSinceSample)
            VpnBridgeTraffic.sample(101, 5, null, 23000)
            assertFalse(VpnBridgeTraffic.readAt(context, 23000).available)
        } finally { VpnBridgeTraffic.clear(101, 5) }
    }

    @Test fun newSelectionNonXrayAndStopNeverReuseOldRate() {
        active("first")
        VpnBridgeTraffic.transition(201, 8, HostsVpnService.MODE_XRAY, "first", true, 1000)
        VpnBridgeTraffic.sample(201, 8, longArrayOf(1, 10, 20), 2000)
        VpnBridgeTraffic.sample(201, 8, longArrayOf(1, 20, 40), 3000)
        assertTrue(VpnBridgeTraffic.readAt(context, 3000).available)
        active("second")
        VpnBridgeTraffic.transition(201, 9, HostsVpnService.MODE_XRAY, "second", true, 4000)
        try {
            VpnBridgeTraffic.sample(201, 8, longArrayOf(1, 900, 900), 5000)
            assertFalse(VpnBridgeTraffic.readAt(context, 5000).available)
            assertFalse(VpnBridgeTraffic.readAt(context, 5000).totalsAvailable)
            assertEquals(1000L, VpnBridgeTraffic.readAt(context, 5000).connectedForMillis)
            active("", HostsVpnService.MODE_BASIC)
            VpnBridgeTraffic.transition(201, 9, HostsVpnService.MODE_BASIC, "", true, 6000)
            VpnBridgeTraffic.sample(201, 9, longArrayOf(1, 30, 60), 7000)
            assertFalse(VpnBridgeTraffic.readAt(context, 7000).available)
            assertEquals(1000L, VpnBridgeTraffic.readAt(context, 7000).connectedForMillis)
        } finally { VpnBridgeTraffic.clear(201, 9) }
        assertEquals(-1L, VpnBridgeTraffic.readAt(context, 8000).connectedForMillis)
    }
}
