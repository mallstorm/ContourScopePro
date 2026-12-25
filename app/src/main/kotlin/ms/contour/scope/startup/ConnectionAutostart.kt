package ms.contour.scope.startup

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import ms.contour.scope.dpi.DpiAutostart
import ms.contour.scope.dpi.DpiEngine
import ms.contour.scope.dpi.DpiPhase
import ms.contour.scope.dpi.DpiRuntime
import ms.contour.scope.dpi.DpiStore
import ms.contour.scope.uce.AppRouteAutostart
import ms.contour.scope.VpnNetworkCoordinator
import ms.contour.scope.vpn.session.VpnOrigin
import ms.contour.scope.vpn.session.VpnSessionManager

/** Composition entry point: DPI and app routes are siblings, neither owns the other. */
object ConnectionAutostart {
    @Synchronized fun resume(context: Context) {
        val cfg = DpiStore.load(context)
        val routesWanted = AppRouteAutostart.wanted(context)
        if (!cfg.autostart && !routesWanted) return
        val vpnAvailable = runCatching {
            !VpnSessionManager.slot.phase.occupies &&
                VpnSessionManager.consentIntent(context) == null &&
                !VpnNetworkCoordinator.snapshot(context).vpnPresent
        }.getOrDefault(false)
        val p = DpiAutostart.plan(cfg.autostart, cfg.isVpn, routesWanted, vpnAvailable)
        if ((p.proxy || p.dpiVpn) && !DpiRuntime.running &&
            DpiRuntime.state.value.phase != DpiPhase.STARTING && DpiEngine.available(context)) {
            // Submit the proxy first, within the BOOT_COMPLETED foreground-start exemption.
            runCatching { VpnSessionManager.startDpi(context, p.dpiVpn, VpnOrigin.AUTOMATIC) }
        }
        if (p.routes) AppRouteAutostart.resume(context)
    }
}

/** Single receiver for boot and application upgrades. */
class ConnectionBootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == Intent.ACTION_BOOT_COMPLETED || intent.action == Intent.ACTION_MY_PACKAGE_REPLACED)
            ConnectionAutostart.resume(context)
    }
}
