package ms.contour.scope.nav

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Build
import androidx.compose.material.icons.rounded.Checklist
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.Home
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.lifecycle.ViewModel
import ms.contour.scope.core.SmartInput

/** Раздел, открытый из вкладки, сохраняет её как точку возврата. */
enum class Tab(val title: String, val icon: ImageVector) {
    HOME("Главная", Icons.Rounded.Home), TOOLS("Инструменты", Icons.Rounded.Build),
    TASKS("Задачи", Icons.Rounded.Checklist), DATA("Данные", Icons.Rounded.Folder)
}

/** Общее состояние оболочки: вкладка, открытый раздел и «поручения» экранам от умной строки. */
class AppState : ViewModel() {
    var tab by mutableStateOf(Tab.HOME)
    private data class Route(val name: String, val tab: Int, val targets: String?, val id: Int)
    private val routes = mutableStateListOf<Route>()
    private var nextRouteId = 0
    val route get() = routes.lastOrNull()?.name
    val routeTab get() = routes.lastOrNull()?.tab ?: 0
    val routeTargets get() = routes.lastOrNull()?.targets
    val routeNonce get() = routes.lastOrNull()?.id ?: 0
    val routeKeys get() = routes.map { "route-${it.id}" }.toSet()
    var dataTab by mutableIntStateOf(0)
    var dataNonce by mutableIntStateOf(0)
    var siteRequest by mutableStateOf<String?>(null)
    var siteReportRequest by mutableStateOf<String?>(null)
    var siteCrawlRequest by mutableStateOf<Boolean?>(null)
    var tvSourcesRequest by mutableStateOf(false)
    var tvCheckRequest by mutableStateOf(false)
    var ipRequest by mutableStateOf<String?>(null)
    var subnetRequest by mutableStateOf<String?>(null)
    var playlistRequest by mutableStateOf<String?>(null)
    var streamRequest by mutableStateOf<String?>(null)
    /** Ссылка сервера (vless://… и др.) из QR-кода: экран VPN добавит её и сбросит поле. */
    var serverRequest by mutableStateOf<String?>(null)

    fun selectTab(target: Tab) { routes.clear(); tab = target }

    /** Открывает раздел поверх текущей вкладки. «data» и «tasks» — это вкладки, а не разделы. */
    fun openRoute(name: String, subTab: Int = 0, targets: String? = null) {
        when (name) {
            "data" -> { dataTab = subTab; dataNonce++; selectTab(Tab.DATA) }
            "tasks" -> selectTab(Tab.TASKS)
            else -> {
                if (route == name) closeRoute()
                routes.add(Route(name, subTab, targets, ++nextRouteId))
            }
        }
    }

    fun closeRoute() { if (routes.isNotEmpty()) routes.removeAt(routes.lastIndex) }

    /** Открывает подходящий инструмент для введённого текста. Возвращает false, если текст пуст. */
    fun open(text: String): Boolean {
        val trimmed = text.trim()
        if (SERVER_SCHEMES.any { trimmed.startsWith(it, ignoreCase = true) }) { serverRequest = trimmed; openRoute("vpn", 1); return true }
        val r = SmartInput.detect(text)
        when (r.kind) {
            SmartInput.Kind.EMPTY -> return false
            SmartInput.Kind.URL, SmartInput.Kind.DOMAIN -> { siteRequest = r.value; openRoute("site") }
            SmartInput.Kind.IPV4, SmartInput.Kind.IPV6, SmartInput.Kind.ASN, SmartInput.Kind.TEXT -> { ipRequest = r.value; openRoute("ip") }
            SmartInput.Kind.CIDR -> { subnetRequest = r.value; openRoute("ip") }
            SmartInput.Kind.PLAYLIST -> { playlistRequest = r.value; openRoute("tv") }
            SmartInput.Kind.STREAM -> { streamRequest = r.value; openRoute("tv") }
        }
        return true
    }
}

private val SERVER_SCHEMES = listOf("vless://", "vmess://", "trojan://", "ss://", "hysteria2://", "hy2://")
