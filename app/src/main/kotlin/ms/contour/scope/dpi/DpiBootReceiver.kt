package ms.contour.scope.dpi

import android.content.Context
import android.os.SystemClock

/** Pure restoration policy and readiness of the local DPI proxy. */
object DpiAutostart {
    data class Plan(val proxy: Boolean, val routes: Boolean, val dpiVpn: Boolean)

    fun plan(dpiWanted: Boolean, dpiIsVpn: Boolean, routesWanted: Boolean, vpnAvailable: Boolean): Plan =
        Plan(proxy = dpiWanted && !dpiIsVpn,
            routes = routesWanted && vpnAvailable,
            dpiVpn = dpiWanted && dpiIsVpn && !routesWanted && vpnAvailable)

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
