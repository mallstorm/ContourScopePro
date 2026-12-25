package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.vpn.session.VpnSessionManager
import ms.contour.scope.vpn.session.VpnRestoreStore

/**
 * Маршруты по приложениям, включённые пользователем, поднимаются снова после перезагрузки, обновления приложения
 * и остановки процесса системой. Выключение кнопкой, отзыв VPN и ошибка снимают отметку: заново они сами не включаются.
 */
object AppRouteAutostart {
    fun wanted(context: Context): Boolean = VpnRestoreStore.routesWanted(context)
    fun set(context: Context, value: Boolean) { VpnRestoreStore.setRoutesWanted(context, value) }

    /** Нужно ли запускать службу сейчас: маршруты были включены и системное разрешение VPN уже выдано. */
    fun shouldResume(wanted: Boolean, consentGranted: Boolean) = wanted && consentGranted

    fun resume(context: Context) {
        if (!shouldResume(wanted(context), VpnSessionManager.consentIntent(context) == null) ||
            VpnSessionManager.slot.phase.occupies) return
        try { VpnSessionManager.startAppRoutes(context, ms.contour.scope.vpn.session.VpnOrigin.AUTOMATIC) } catch (_: Exception) { }
    }
}
