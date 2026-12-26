package ms.contour.scope.vpn.session

import android.content.Context
import android.content.Intent

/**
 * Имена сервисов-исполнителей и их команд. Менеджер не зависит от их классов:
 * исполнители зависят от менеджера, обратной зависимости нет. Совпадение значений проверяет VpnContractTest.
 */
object VpnContract {
    const val SESSION = "vpn_session_ticket"
    const val AUTOMATIC_RESTORE = "vpn_automatic_restore"
    const val HOSTS_SERVICE = "ms.contour.scope.HostsVpnService"
    const val APP_ROUTES_SERVICE = "ms.contour.scope.uce.AppRouteService"
    const val DPI_VPN_SERVICE = "ms.contour.scope.dpi.DpiVpnService"
    const val DPI_PROXY_SERVICE = "ms.contour.scope.dpi.DpiService"

    const val HOSTS_START = "ms.contour.scope.hosts.START"
    const val HOSTS_STOP = "ms.contour.scope.hosts.STOP"
    const val HOSTS_RELOAD = "ms.contour.scope.hosts.RELOAD"
    const val HOSTS_ROTATE = "ms.contour.scope.hosts.ROTATE_XRAY"
    const val ROTATION_ID = "rotation_request_id"
    const val ROTATION_FROM = "rotation_from"
    const val ROTATION_TO = "rotation_to"
    const val HOSTS_MODE = "mode"
    const val HOSTS_DIRECT = "direct_mode"
    const val HOSTS_SINGBOX_ID = "singbox_profile_id"
    const val HOSTS_PREFS = "hosts_manager_state"
    const val HOSTS_STATE_KEY = "lifecycleState"
    const val APP_ROUTES_START = "ms.contour.scope.approutes.START"
    const val APP_ROUTES_STOP = "ms.contour.scope.approutes.STOP"
    const val DPI_START = "ms.contour.scope.dpi.START"
    const val DPI_STOP = "ms.contour.scope.dpi.STOP"

    fun intent(context: Context, service: String, action: String): Intent =
        Intent().setClassName(context, service).setAction(action)
}
