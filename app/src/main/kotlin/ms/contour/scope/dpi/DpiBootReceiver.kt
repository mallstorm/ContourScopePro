package ms.contour.scope.dpi

import android.content.Context
import android.os.SystemClock
import ms.contour.scope.uce.AppRouteAutostart
import ms.contour.scope.VpnNetworkCoordinator
import ms.contour.scope.vpn.session.VpnOrigin
import ms.contour.scope.vpn.session.VpnSessionManager

/** One boot/upgrade entry point: a local proxy can coexist with app routes; two VPNs cannot. */
object DpiAutostart {
    data class Plan(val proxy: Boolean, val routes: Boolean, val dpiVpn: Boolean)

    fun plan(dpiWanted: Boolean, dpiIsVpn: Boolean, routesWanted: Boolean, vpnAvailable: Boolean): Plan =
        Plan(proxy = dpiWanted && !dpiIsVpn,
            routes = routesWanted && vpnAvailable,
            dpiVpn = dpiWanted && dpiIsVpn && !routesWanted && vpnAvailable)

    @Synchronized fun resume(context: Context) {
        val cfg = DpiStore.load(context)
        val routesWanted = AppRouteAutostart.wanted(context)
        if (!cfg.autostart && !routesWanted) return
        val vpnAvailable = runCatching {
            !VpnSessionManager.slot.phase.occupies &&
                VpnSessionManager.consentIntent(context) == null &&
                !VpnNetworkCoordinator.snapshot(context).vpnPresent
        }.getOrDefault(false)
        val p = plan(cfg.autostart, cfg.isVpn, routesWanted, vpnAvailable)
        if ((p.proxy || p.dpiVpn) && !DpiRuntime.running &&
            DpiRuntime.state.value.phase != DpiPhase.STARTING && DpiEngine.available(context)) {
            // Submit the proxy first, within the BOOT_COMPLETED foreground-start exemption.
            runCatching { VpnSessionManager.startDpi(context, p.dpiVpn, VpnOrigin.AUTOMATIC) }
        }
        if (p.routes) AppRouteAutostart.resume(context)
    }

    /** Called on the routing worker only. Other cards continue even if a local proxy fails to start. */
    fun awaitProxy(context: Context, expectedPort: Int, timeoutMs: Long = 9000): Boolean {
        val end = SystemClock.elapsedRealtime() + timeoutMs
        while (true) {
            if (DpiRuntime.running && DpiRuntime.ownedBy("service")) return DpiRuntime.port == expectedPort
            if (!DpiStore.autostart(context) || DpiRuntime.state.value.phase == DpiPhase.ERROR ||
                SystemClock.elapsedRealtime() >= end) return false
            try { Thread.sleep(100) } catch (_: InterruptedException) { Thread.currentThread().interrupt(); return false }
        }
    }
}
