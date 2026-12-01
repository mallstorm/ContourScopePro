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
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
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
            "protect" -> ProtectScreen(-1, 0, state)
            "vpn" -> RoutingContent(ms.contour.scope.uce.RoutingTab.VPN, tab, targets, state, onBack)
            "tls-inspector" -> ProtectScreen(3, 0, state)
            "https-content" -> { BackHeader("HTTPS · содержимое", onBack); HttpsContentScreen() }
            "settings" -> { BackHeader("Настройки", onBack); SettingsScreen() }
            "ipdb" -> { BackHeader("База адресов", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.IP); IpDbScreen(tab) }
            "tvmask" -> { BackHeader("Поиск ТВ по маске ссылки", onBack); ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.TV); MaskSearchScreen() }
            "dpi" -> ProtectScreen(1, 0, state)
            "anon" -> ProtectScreen(2, 0, state)
            "keys" -> RoutingContent(if (tab == ms.contour.scope.uce.RoutingTab.SINGLE) tab else ms.contour.scope.uce.RoutingTab.APPS, 0, targets, state, onBack)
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

/** «Маршрутизация»: прежние разделы «VPN» и «Центр подключений» в одном экране; [vpnTab] — вкладка VPN, 0 — главная. */
@Composable
private fun RoutingContent(start: Int, vpnTab: Int, requestedServer: String?, state: AppState?, onBack: () -> Unit) {
    val context = LocalContext.current
    var legacy by rememberSaveable { mutableStateOf(false) }
    if (legacy) {
        androidx.activity.compose.BackHandler { legacy = false }
        ms.contour.scope.keys.KeyHubScreen({ legacy = false }, onVpnServer = { id ->
            if (state != null) state.openRoute("vpn", 1, id)
            else open(context, ToolActivity::class.java) {
                putExtra("screen", "vpn")
                putExtra("tab", 1)
                putExtra("targets", id)
            }
        })
    } else ms.contour.scope.uce.UceScreen(onBack, { legacy = true }, start, if (vpnTab == 0) 8 else vpnTab.coerceIn(0, 9)) { page ->
        ms.contour.scope.vpn.VpnScreen(initialTab = page, importLink = state?.serverRequest, onImportDone = { state?.serverRequest = null },
            showTabs = false, requestedServer = requestedServer, onKeys = { state?.openRoute("keys") })
    }
}
