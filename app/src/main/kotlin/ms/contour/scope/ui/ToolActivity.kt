package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.data.DataScreen
import ms.contour.scope.design.AppTheme
import ms.contour.scope.design.BackHeader
import ms.contour.scope.design.LocalBackAction
import ms.contour.scope.design.open
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import ms.contour.scope.ip.IpDbScreen
import ms.contour.scope.net.NetworkScreen
import ms.contour.scope.site.BatchScreen
import ms.contour.scope.site.MetricsScreen
import ms.contour.scope.tv.MaskSearchScreen
import ms.contour.scope.tv.TvLanScreen
import ms.contour.scope.vpn.HttpsContentScreen
import ms.contour.scope.uce.RoutingTab
import ms.contour.scope.wifi.WifiScreen

/** Экраны второго уровня для внешних запусков (уведомления, ярлыки); внутри приложения их показывает оболочка через [ToolContent]. */
class ToolActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        val screen = intent.getStringExtra("screen") ?: "network"
        val tab = intent.getIntExtra("tab", 0)
        val targets = intent.getStringExtra("targets")
        setContent {
            AppTheme {
                Column(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).navigationBarsPadding().imePadding()) {
                    ToolContent(screen, tab, targets) { finish() }
                }
            }
        }
    }
}

/** Содержимое экрана инструмента с шапкой «назад»; общее для ToolActivity и оболочки. */
@Composable
fun ToolContent(screen: String, tab: Int, targets: String?, state: AppState? = null, onBack: () -> Unit) {
    val context = LocalContext.current
    CompositionLocalProvider(LocalBackAction provides onBack) { Column(Modifier.fillMaxSize()) {
        when (screen) {
            "data" -> { BackHeader("Мои данные", onBack); DataScreen(tab) }
            "protect" -> ProtectScreen(-1, state, onBack)
            "vpn" -> RoutingContent(RoutingTab.APPS, if (tab == 0) 8 else if (tab == 4) 8 else tab, targets, state, onBack, deviceEntry = tab != 4)
            "tls-inspector" -> { BackHeader("Записи и TLS · рукопожатия", onBack); TlsInspectorScreen() }
            "https-content" -> { BackHeader("HTTPS · содержимое", onBack); HttpsContentScreen() }
            "settings" -> { BackHeader("Настройки", onBack); SettingsScreen() }
            "ipdb" -> { BackHeader("База адресов", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.IP); IpDbScreen(tab) }
            "tvmask" -> { BackHeader("Поиск ТВ по маске ссылки", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.TV); MaskSearchScreen() }
            "dpi" -> ProtectScreen(1, state, onBack)
            "smartdns" -> {
                BackHeader("Smart DNS", onBack)
                val routes by ms.contour.scope.uce.AppRouteService.state.collectAsState()
                val traffic = if (routes.phase == ms.contour.scope.uce.AppRoutesPhase.ON && !routes.applying)
                    routes.dnsTraffic.mapValues { (_, value) -> value.label() + if (value.active) " · передача" else "" }
                    else emptyMap()
                ms.contour.scope.smartdns.SmartDnsScreen(traffic)
            }
            "blocking" -> { BackHeader("Диагностика блокировок", onBack); ms.contour.scope.accessdiagnostics.BlockingScreen() }
            "anon" -> ProtectScreen(2, state, onBack)
            "keys" -> RoutingContent(tab.takeIf { it in listOf(RoutingTab.SINGLE, RoutingTab.SCANNER, RoutingTab.SERVERS, RoutingTab.SOURCES) } ?: RoutingTab.APPS,
                if (state?.serverRequest.isNullOrBlank()) 8 else 1, targets, state, onBack)
            "tvlan" -> { BackHeader("ТВ в локальной сети", onBack); TvLanScreen() }
            "metrics" -> { BackHeader("Метрики поиска", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.SITE); MetricsScreen(targets) }
            "batch" -> { BackHeader("Проверка списка сайтов", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.SITE); BatchScreen() }
            "satellite" -> {
                var fullscreen by rememberSaveable { mutableStateOf(false) }
                if (!fullscreen) BackHeader("Спутниковая антенна", onBack)
                Column(if (fullscreen) Modifier.statusBarsPadding() else Modifier) {
                    ms.contour.scope.satellite.DishScreen { fullscreen = it }
                }
            }
            "radio" -> {
                var fullscreen by rememberSaveable { mutableStateOf(false) }
                if (!fullscreen) BackHeader("Радиомонитор", onBack)
                Column(if (fullscreen) Modifier.statusBarsPadding() else Modifier) {
                    ms.contour.scope.radio.RadioScreen(tab, wifi = { WifiScreen() }) { fullscreen = it }
                }
            }
            "wifi" -> { BackHeader("Диагностика Wi-Fi", onBack); WifiScreen() }
            else -> NetworkScreen(tab, targets)
        }
    } }
}

/** Старые ярлыки и уведомления ведут в тот же экран подключения. */
@Composable
private fun RoutingContent(start: Int, vpnTab: Int, requestedServer: String?, state: AppState?, onBack: () -> Unit, deviceEntry: Boolean = false) {
    val context = LocalContext.current
    var legacy by rememberSaveable { mutableStateOf(false) }
    val holder = rememberSaveableStateHolder()
    if (legacy) {
        androidx.activity.compose.BackHandler { legacy = false }
        ms.contour.scope.keys.KeyHubScreen({ legacy = false }, onVpnServer = { id ->
            legacy = false
            if (state != null) state.openRoute("vpn", 1, id)
            else open(context, ToolActivity::class.java) {
                putExtra("screen", "vpn")
                putExtra("tab", 1)
                putExtra("targets", id)
            }
        }, onSingBoxSelected = {
            legacy = false
            if (state != null) state.openRoute("vpn", 0, "sing-box:selected")
            else open(context, ToolActivity::class.java) { putExtra("screen", "vpn"); putExtra("targets", "sing-box:selected") }
        })
    } else holder.SaveableStateProvider("routing-hub") {
        val hosts by rememberVpnLifecycle()
        ms.contour.scope.uce.UceScreen(onBack, { legacy = true }, start, hostsLifecycle = hosts,
        initialDevice = deviceEntry || !state?.serverRequest.isNullOrBlank(), initialPage = vpnTab) { page, device, selectPage ->
            if (page == 5 && !device) ms.contour.scope.uce.AppRoutesLog()
            else ms.contour.scope.vpn.DeviceRoutingPanel(page, importLink = state?.serverRequest,
                onImportDone = { state?.serverRequest = null },
                requestedServer = requestedServer?.takeUnless { it == "sing-box:selected" }, deviceProfile = device,
                selectSingBox = requestedServer == "sing-box:selected", onScanner = { legacy = true }, onPage = selectPage,
                qrScanner = { onResult, onClose -> ms.contour.scope.scan.QrScannerDialog(onResult = onResult, onClose = onClose) })
        }
    }
}
