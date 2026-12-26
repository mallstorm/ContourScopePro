package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.vpn.session.VpnSessionManager
import ms.contour.scope.vpn.session.VpnRestoreStore

/**
 * Маршруты по приложениям, включённые пользователем, поднимаются снова после перезагрузки, обновления приложения
 * и остановки процесса системой. Только явное выключение или отзыв VPN снимают отметку.
 * Ошибка сети не меняет намерение пользователя.
 */
object AppRouteAutostart {
    fun wanted(context: Context): Boolean = VpnRestoreStore.routesWanted(context)
    fun set(context: Context, value: Boolean) { VpnRestoreStore.setRoutesWanted(context, value) }

    /** Нужно ли запускать службу сейчас: маршруты были включены и системное разрешение VPN уже выдано. */
    fun shouldResume(wanted: Boolean, consentGranted: Boolean) = wanted && consentGranted

    /** Сеть может появиться намного позже загрузки. Ожидаем её с умеренной частотой;
     * на уже доступной сети ограничиваем число повторов, чтобы не зациклиться на ошибке конфигурации. */
    internal fun retryDelaySeconds(wanted: Boolean, consentGranted: Boolean, sessionCurrent: Boolean,
                                   networkReady: Boolean, failures: Int): Long? {
        if (!shouldResume(wanted, consentGranted) || !sessionCurrent) return null
        if (!networkReady) return 15L
        return listOf(2L, 5L, 10L, 20L, 30L, 60L).getOrNull(failures)
    }

    fun resume(context: Context) {
        if (!shouldResume(wanted(context), VpnSessionManager.consentIntent(context) == null) ||
            VpnSessionManager.slot.phase.occupies) return
        try { VpnSessionManager.startAppRoutes(context, ms.contour.scope.vpn.session.VpnOrigin.AUTOMATIC) } catch (_: Exception) { }
    }
}
