package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab
import ms.contour.scope.design.AppTheme
import ms.contour.scope.design.LocalBackAction
import ms.contour.scope.design.LocalQrScan
import ms.contour.scope.design.copyText
import ms.contour.scope.design.open
import ms.contour.scope.design.toast
import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.animation.Crossfade
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.windowInsetsBottomHeight
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.imePadding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Build
import androidx.compose.material.icons.rounded.Checklist
import androidx.compose.material.icons.rounded.Dashboard
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import ms.contour.scope.scan.QrScannerDialog
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.lifecycle.ViewModel
import ms.contour.scope.VpnStateRecovery
import ms.contour.scope.core.SmartInput
import ms.contour.scope.ip.IpScreen
import ms.contour.scope.site.SiteScreen
import ms.contour.scope.tv.TvScreen

class ShellActivity : ComponentActivity() {
    private val state: AppState by viewModels()
    private var showIntro by mutableStateOf(false)
    companion object { private var launcherIntroShown = false }

    override fun onCreate(savedInstanceState: Bundle?) {
        // Если системный процесс VPN был перезапущен — возвращаем пользователя в Hosts Manager, как в 0.39.
        val recovered = try { ms.contour.scope.vpn.session.VpnSessionManager.recover(this) } catch (e: Throwable) { false }
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        if (savedInstanceState == null) handle(intent)
        val launcher = intent?.action == Intent.ACTION_MAIN && intent?.hasCategory(Intent.CATEGORY_LAUNCHER) == true
        showIntro = savedInstanceState == null && launcher && !launcherIntroShown && !recovered &&
            android.animation.ValueAnimator.areAnimatorsEnabled()
        if (launcher) launcherIntroShown = true
        setContent {
            if (showIntro) {
                LaunchedEffect(Unit) {
                    androidx.core.view.WindowCompat.getInsetsController(window, window.decorView).apply {
                        isAppearanceLightStatusBars = false
                        isAppearanceLightNavigationBars = false
                    }
                }
                BackHandler { showIntro = false }
                PhaseSplash(Modifier.fillMaxSize()) { showIntro = false }
            } else AppTheme { Shell(state) }
        }
        if (recovered) window.decorView.post { state.openRoute("vpn") }
        else if (savedInstanceState == null) window.decorView.post {
            // Fallback for devices which suppress boot broadcasts. Never opens a consent screen.
            runCatching { ms.contour.scope.startup.ConnectionAutostart.resume(this) }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        showIntro = false
        handle(intent)
    }

    private fun handle(intent: Intent?) {
        if (intent == null) return
        // Старые значения «tab» из уведомлений и ярлыков сохраняются: ТВ, сайт, IP, «Ещё».
        when (intent.getStringExtra("tab")) {
            "tv" -> state.openRoute("tv"); "site" -> state.openRoute("site"); "ip" -> state.openRoute("ip")
            "more" -> state.selectTab(Tab.TOOLS); "tasks" -> state.selectTab(Tab.TASKS); "data" -> state.selectTab(Tab.DATA)
        }
        intent.getStringExtra("route")?.let { state.openRoute(it, intent.getIntExtra("routeTab", 0), intent.getStringExtra("targets")) }
        if (intent.action == Intent.ACTION_SEND) intent.getStringExtra(Intent.EXTRA_TEXT)?.let { shared ->
            val candidate = shared.lineSequence().map { it.trim() }.firstOrNull { it.startsWith("http", true) } ?: shared.trim()
            state.open(candidate.take(2000))
        }
    }
}

@Composable
fun Shell(state: AppState) {
    val count = rememberActiveTaskCount()
    val sections = rememberSaveableStateHolder()
    var previousRoutes by remember { mutableStateOf(emptySet<String>()) }
    val routeKeys = state.routeKeys
    LaunchedEffect(routeKeys) {
        (previousRoutes - routeKeys).forEach(sections::removeState)
        previousRoutes = routeKeys
    }
    val imeUp = WindowInsets.ime.getBottom(LocalDensity.current) > 0
    BackHandler(enabled = state.route != null || state.tab != Tab.HOME) {
        if (state.route != null) state.closeRoute() else state.tab = Tab.HOME
    }
    var scanning by remember { mutableStateOf(false) }
    var wifiQr by remember { mutableStateOf<String?>(null) }
    val context = LocalContext.current
    if (scanning) QrScannerDialog(onClose = { scanning = false }, onResult = { text ->
        scanning = false
        if (text.startsWith("WIFI:", ignoreCase = true)) wifiQr = text else if (!state.open(text)) toast(context, "Пустой QR-код")
    })
    wifiQr?.let { raw ->
        fun field(key: String) = Regex("(?:^|;|:)$key:((?:\\\\.|[^;])*)").find(raw.removePrefix("WIFI:"))?.groupValues?.get(1)?.replace(Regex("\\\\(.)"), "$1").orEmpty()
        val ssid = field("S"); val password = field("P")
        AlertDialog(onDismissRequest = { wifiQr = null }, title = { Text("Wi-Fi из QR-кода") },
            text = { Text("Сеть: " + ssid.ifEmpty { "—" } + "\nПароль: " + password.ifEmpty { "нет" }) },
            confirmButton = { TextButton(onClick = { if (password.isNotEmpty()) copyText(context, password, "Пароль скопирован"); wifiQr = null }) { Text(if (password.isNotEmpty()) "Копировать пароль" else "Закрыть") } },
            dismissButton = { TextButton(onClick = { wifiQr = null }) { Text("Закрыть") } })
    }
    CompositionLocalProvider(LocalQrScan provides { scanning = true }) {
    Column(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).imePadding()) {
        Box(Modifier.weight(1f).fillMaxWidth()) {
            val route = state.route
            if (route != null) {
                sections.SaveableStateProvider("route-${state.routeNonce}") {
                    CompositionLocalProvider(LocalBackAction provides { state.closeRoute() }) { RouteHost(state, route) }
                }
            } else {
                Crossfade(targetState = state.tab, label = "tab") { tab ->
                    sections.SaveableStateProvider("tab-${tab.name}") {
                        when (tab) {
                            Tab.HOME -> HomeScreen(state)
                            Tab.TOOLS -> ToolsScreen(state)
                            Tab.TASKS -> TasksScreen(state)
                            Tab.DATA -> key(state.dataNonce) { DataHub(state, state.dataTab) }
                        }
                    }
                }
            }
        }
        if (!imeUp) {
            if (state.route == "radio" || state.route == "satellite") {
                Spacer(Modifier.windowInsetsBottomHeight(WindowInsets.navigationBars))
            } else BottomBar4(state.tab, count) { state.selectTab(it) }
        }
    }
    }
}

@Composable
private fun RouteHost(state: AppState, route: String) {
    when (route) {
        "site" -> SiteScreen(state)
        "ip" -> IpScreen(state)
        "tv" -> TvScreen(state)
        else -> key(state.routeNonce) { ToolContent(route, state.routeTab, state.routeTargets, state) { state.closeRoute() } }
    }
}
