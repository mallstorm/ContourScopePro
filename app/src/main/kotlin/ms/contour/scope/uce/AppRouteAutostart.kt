package ms.contour.scope.uce

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import ms.contour.scope.vpn.session.VpnSessionManager

/**
 * Маршруты по приложениям, включённые пользователем, поднимаются снова после перезагрузки, обновления приложения
 * и остановки процесса системой. Выключение кнопкой, отзыв VPN и ошибка снимают отметку: заново они сами не включаются.
 */
object AppRouteAutostart {
    private const val PREFS = "app_route_autostart"
    private const val KEY = "wanted"

    fun wanted(context: Context): Boolean = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(KEY, false)

    fun set(context: Context, value: Boolean) { context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(KEY, value).commit() }

    /** Нужно ли запускать службу сейчас: маршруты были включены и системное разрешение VPN уже выдано. */
    fun shouldResume(wanted: Boolean, consentGranted: Boolean) = wanted && consentGranted

    fun resume(context: Context) {
        if (!shouldResume(wanted(context), VpnSessionManager.consentIntent(context) == null) ||
            VpnSessionManager.slot.phase.occupies) return
        try { VpnSessionManager.startAppRoutes(context, ms.contour.scope.vpn.session.VpnOrigin.AUTOMATIC) } catch (_: Exception) { }
    }
}

/** Включает маршруты после перезагрузки телефона и после обновления приложения. */
class AppRouteBootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == Intent.ACTION_BOOT_COMPLETED || intent.action == Intent.ACTION_MY_PACKAGE_REPLACED)
            ms.contour.scope.dpi.DpiAutostart.resume(context)
    }
}
