package ms.contour.scope.vpn.session

import android.content.ComponentName
import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import androidx.test.core.app.ApplicationProvider
import org.junit.After
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28])
class VpnDispatchTest {
    private class Commands(base: Context) : ContextWrapper(base) {
        val sent = mutableListOf<Intent>()
        var reject = false
        override fun startForegroundService(service: Intent): ComponentName? {
            if (reject) throw IllegalStateException("Android rejected start")
            sent += service; return service.component
        }
        override fun startService(service: Intent): ComponentName? { sent += service; return service.component }
    }
    private fun context() = Commands(ApplicationProvider.getApplicationContext())
    @After fun reset() {
        val m = VpnSessionManager
        m.slot.owner?.let { m.report(it, VpnPhase.IDLE, "", m.slot.request) }
    }
    @Test fun refusedAppRouteLaunchDoesNotDispatchAnything() {
        val c = context(); val m = VpnSessionManager
        val ticket = m.startHosts(c, "XRAY")
        assertTrue(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE, "", ticket))
        c.sent.clear()
        assertThrows(IllegalStateException::class.java) { m.startAppRoutes(c) }
        assertTrue(c.sent.isEmpty())
        assertEquals(ticket, m.slot.request)
    }
    @Test fun rejectedAndroidLaunchRollsBackStarting() {
        val c = context().apply { reject = true }
        assertThrows(IllegalStateException::class.java) { VpnSessionManager.startHosts(c, "XRAY") }
        assertEquals(VpnPhase.ERROR, VpnSessionManager.slot.phase)
    }
    @Test fun oldUceStopCannotStopNewUserSession() {
        val c = context(); val m = VpnSessionManager
        val old = m.startHosts(c, "XRAY", requester = "uce")
        m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE, "", old)
        assertTrue(m.uceOwnsHostSession())
        assertTrue(m.stopHosts(c, old))
        m.report(VpnOwner.HOSTS_XRAY, VpnPhase.IDLE, "", old)
        val fresh = m.startHosts(c, "XRAY")
        m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE, "", fresh)
        c.sent.clear()
        assertFalse(m.stopHosts(c, old))
        assertFalse(m.uceOwnsHostSession())
        assertTrue(c.sent.isEmpty())
        assertEquals(fresh, m.slot.request)
    }
    @Test fun automaticAppRouteStartCannotReplaceHosts() {
        val c = context(); val m = VpnSessionManager
        m.startHosts(c, "BASIC")
        c.sent.clear()
        assertThrows(IllegalStateException::class.java) { m.startAppRoutes(c, VpnOrigin.AUTOMATIC) }
        assertTrue(c.sent.isEmpty())
    }
    @Test fun unstartedReservationCanBeCancelledWithoutCreatingService() {
        val c = context(); val m = VpnSessionManager
        val id = m.reserveHosts("XRAY", "uce")
        assertTrue(m.stopHosts(c, id)); assertTrue(c.sent.isEmpty())
        assertEquals(VpnPhase.IDLE, m.slot.phase)
    }
    @Test fun explicitDpiProxyStartAndStopPersistWithoutOwningVpnSlot() {
        val c = context()
        val m = VpnSessionManager
        m.startAppRoutes(c)
        val ticket = m.slot.request
        ms.contour.scope.uce.AppRouteAutostart.set(c, true)
        assertTrue(m.startDpi(c, false))
        assertTrue(ms.contour.scope.dpi.DpiStore.autostart(c))
        assertEquals(VpnOwner.APP_ROUTES, m.slot.owner)
        m.stopDpi(c)
        assertFalse(ms.contour.scope.dpi.DpiStore.autostart(c))
        assertTrue(ms.contour.scope.uce.AppRouteAutostart.wanted(c))
        assertEquals(ticket, m.slot.request)
        assertEquals(VpnOwner.APP_ROUTES, m.slot.owner)
    }
    @Test fun stoppingRoutesDoesNotDisableDpiRestore() {
        val c = context()
        val m = VpnSessionManager
        m.startAppRoutes(c)
        ms.contour.scope.uce.AppRouteAutostart.set(c, true)
        assertTrue(m.startDpi(c, false))
        assertTrue(m.stopAppRoutes(c))
        assertFalse(ms.contour.scope.uce.AppRouteAutostart.wanted(c))
        assertTrue(ms.contour.scope.dpi.DpiStore.autostart(c))
    }
    @Test fun routeIntentPersistsAfterErrorButManualStopPreventsRedispatch() {
        val c = context(); val m = VpnSessionManager
        assertTrue(m.startAppRoutes(c))
        assertTrue(VpnRestoreStore.routesWanted(c))
        assertFalse(c.sent.last().getBooleanExtra(VpnContract.AUTOMATIC_RESTORE, false))
        val ticket = m.slot.request
        assertTrue(m.report(VpnOwner.APP_ROUTES, VpnPhase.ERROR, "network not ready", ticket))
        assertTrue(VpnRestoreStore.routesWanted(c))
        assertTrue(m.startAppRoutes(c, VpnOrigin.AUTOMATIC))
        assertTrue(c.sent.last().getBooleanExtra(VpnContract.AUTOMATIC_RESTORE, false))
        assertTrue(m.stopAppRoutes(c))
        assertFalse(VpnRestoreStore.routesWanted(c))
        m.report(VpnOwner.APP_ROUTES, VpnPhase.IDLE, "", m.slot.request)
        c.sent.clear()
        assertFalse(m.startAppRoutes(c, VpnOrigin.AUTOMATIC))
        assertTrue(c.sent.isEmpty())
    }

    @Test fun noUntaggedServiceReportCanResurrectStoppedSession() {
        assertFalse(VpnSessionManager.report(VpnOwner.DPI_VPN, VpnPhase.ACTIVE))
    }
}
