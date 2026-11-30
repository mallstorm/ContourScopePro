package pro.sitescope.app.ui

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
import pro.sitescope.app.data.DataScreen
import pro.sitescope.app.ip.IpDbScreen
import pro.sitescope.app.net.NetworkScreen
import pro.sitescope.app.site.BatchScreen
import pro.sitescope.app.site.MetricsScreen
import pro.sitescope.app.tv.MaskSearchScreen
import pro.sitescope.app.tv.TvLanScreen
import pro.sitescope.app.vpn.HttpsContentScreen
import pro.sitescope.app.wifi.WifiScreen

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
            "vpn" -> RoutingContent(pro.sitescope.app.uce.RoutingTab.VPN, tab, targets, state, onBack)
            "tls-inspector" -> ProtectScreen(3, 0, state)
            "https-content" -> { BackHeader("HTTPS · содержимое", onBack); HttpsContentScreen() }
            "settings" -> { BackHeader("Настройки", onBack); SettingsScreen() }
            "ipdb" -> { BackHeader("База адресов", onBack); pro.sitescope.app.uce.RouteBar(pro.sitescope.app.uce.RoutedArea.IP); IpDbScreen(tab) }
            "tvmask" -> { BackHeader("Поиск ТВ по маске ссылки", onBack); pro.sitescope.app.uce.RouteBar(pro.sitescope.app.uce.RoutedArea.TV); MaskSearchScreen() }
            "dpi" -> ProtectScreen(1, 0, state)
            "anon" -> ProtectScreen(2, 0, state)
            "keys" -> RoutingContent(if (tab == pro.sitescope.app.uce.RoutingTab.SINGLE) tab else pro.sitescope.app.uce.RoutingTab.APPS, 0, targets, state, onBack)
            "tvlan" -> { BackHeader("ТВ в локальной сети", onBack); TvLanScreen() }
            "metrics" -> { BackHeader("Метрики поиска", onBack); pro.sitescope.app.uce.RouteBar(pro.sitescope.app.uce.RoutedArea.SITE); MetricsScreen(targets) }
            "batch" -> { BackHeader("Проверка списка сайтов", onBack); pro.sitescope.app.uce.RouteBar(pro.sitescope.app.uce.RoutedArea.SITE); BatchScreen() }
            "satellite" -> {
                var fullscreen by rememberSaveable { mutableStateOf(false) }
                if (!fullscreen) BackHeader("Спутниковая антенна", onBack)
                Column(if (fullscreen) Modifier.statusBarsPadding() else Modifier) {
                    pro.sitescope.app.satellite.DishScreen { fullscreen = it }
                }
            }
            "radio" -> {
                var fullscreen by rememberSaveable { mutableStateOf(false) }
                if (!fullscreen) BackHeader("Радиомонитор", onBack)
                Column(if (fullscreen) Modifier.statusBarsPadding() else Modifier) {
                    pro.sitescope.app.radio.RadioScreen(tab) { fullscreen = it }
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
        pro.sitescope.app.keys.KeyHubScreen({ legacy = false }, onVpnServer = { id ->
            if (state != null) state.openRoute("vpn", 1, id)
            else open(context, ToolActivity::class.java) {
                putExtra("screen", "vpn")
                putExtra("tab", 1)
                putExtra("targets", id)
            }
        })
    } else pro.sitescope.app.uce.UceScreen(onBack, { legacy = true }, start, if (vpnTab == 0) 8 else vpnTab.coerceIn(0, 9)) { page ->
        pro.sitescope.app.vpn.VpnScreen(initialTab = page, importLink = state?.serverRequest, onImportDone = { state?.serverRequest = null },
            showTabs = false, requestedServer = requestedServer, onKeys = { state?.openRoute("keys") })
    }
}
