package ms.contour.scope.uce

import android.app.Activity
import android.net.VpnService
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.HeaderChips

/** Разделы «Маршрутизации». Порядок совпадает с порядком кнопок в шапке. */
object RoutingTab {
    const val APPS = 0; const val SCANNER = 2; const val SERVERS = 3
    const val SOURCES = 4; const val MONITOR = 5; const val SETTINGS = 6; const val SINGLE = 7
}

private val routingTabs = listOf(RoutingTab.APPS, RoutingTab.SCANNER, RoutingTab.SERVERS,
    RoutingTab.SOURCES, RoutingTab.MONITOR, RoutingTab.SETTINGS, RoutingTab.SINGLE)

internal fun deviceRoutingProfile(requested: Boolean, owner: ms.contour.scope.vpn.session.VpnFamily?): Boolean =
    when (owner) {
        ms.contour.scope.vpn.session.VpnFamily.APP_ROUTES -> false
        ms.contour.scope.vpn.session.VpnFamily.HOSTS -> true
        else -> requested
    }

/** Карточки — основной экран. Профиль устройства и настройки открываются внутри него. */
@Composable
fun UceScreen(onBack: () -> Unit, onLegacySearch: () -> Unit, initialTab: Int = RoutingTab.APPS,
              hostsLifecycle: String, initialDevice: Boolean = false, initialPage: Int = 8,
              vpnContent: @Composable (Int, Boolean, (Int) -> Unit) -> Unit) {
    val context = LocalContext.current
    val engine = remember { UceEngine.get(context) }
    val slot by ms.contour.scope.vpn.session.VpnSessionManager.state.collectAsStateWithLifecycle()
    val uce by engine.connections.state.collectAsStateWithLifecycle()
    val uceVpn = uce.mode == UceMode.VPN && uce.state !in setOf(ConnectionState.DISCONNECTED, ConnectionState.FAILED)
    var ready by remember { mutableStateOf(false) }
    var failure by remember { mutableStateOf("") }
    var tab by rememberSaveable(initialTab) { mutableIntStateOf(initialTab.takeIf { it in routingTabs } ?: RoutingTab.APPS) }
    var preferDevice by rememberSaveable { mutableStateOf(initialDevice) }
    var detail by rememberSaveable { mutableIntStateOf(initialPage) }
    val owner = slot.owner?.family.takeIf { slot.phase.occupies } ?:
        ms.contour.scope.vpn.session.VpnFamily.HOSTS.takeIf {
            !uceVpn && hostsLifecycle in setOf(ms.contour.scope.HostsVpnService.STATE_ACTIVE,
                ms.contour.scope.HostsVpnService.STATE_STARTING, ms.contour.scope.HostsVpnService.STATE_STOPPING)
        }
    val device = deviceRoutingProfile(preferDevice, owner)
    fun goApps() { tab = RoutingTab.APPS; detail = 8 }
    fun closeDetail() { detail = 8 }
    // Выбор серверов для карточки приложения: пока он открыт, «Серверы» показывают отметки.
    var pickPkg by rememberSaveable { mutableStateOf("") }
    var pickSites by rememberSaveable { mutableStateOf(false) }
    var openCard by rememberSaveable { mutableStateOf("") }
    fun closePicker() { pickPkg = ""; goApps() }
    BackHandler(enabled = pickPkg.isNotEmpty() && tab == RoutingTab.SERVERS) { closePicker() }
    LaunchedEffect(Unit) {
        try { withContext(Dispatchers.IO) { engine.prepare() }; ready = true }
        catch (e: Exception) { failure = "Не удалось открыть базу подключений: ${e.javaClass.simpleName}" }
    }
    CompactRoutingLayout {
        Column(Modifier.fillMaxSize()) {
            AppHeader("Маршрутизация", "Приложения, подключение и серверы",
                onBack = if (tab == RoutingTab.APPS && detail != 8) ({ closeDetail() }) else onBack) {
                HeaderChips(listOf("Подключение", "Сканер", "Серверы", "Источники", "Мониторинг", "Настройки", "Локальный прокси"),
                    routingTabs.indexOf(tab), { tab = routingTabs[it]; pickPkg = ""; closeDetail() },
                    listOf(Icons.Rounded.Apps, Icons.Rounded.Radar, Icons.Rounded.Dns, Icons.Rounded.Source,
                        Icons.Rounded.MonitorHeart, Icons.Rounded.Tune, Icons.Rounded.PowerSettingsNew), revealSelected = tab == RoutingTab.SOURCES)
            }
            BackHandler(enabled = tab == RoutingTab.APPS && detail != 8) { closeDetail() }
            if (tab == RoutingTab.APPS && detail == 8) {
                Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilterChip(selected = !device, enabled = (owner == null || !device) && !uceVpn, onClick = { preferDevice = false }, label = { Text("Карточки приложений") })
                    FilterChip(selected = device, enabled = (owner == null || device) && !uceVpn, onClick = { preferDevice = true }, label = { Text("Профиль устройства") })
                }
            }
            Box(Modifier.weight(1f).fillMaxWidth()) {
                if (tab == RoutingTab.APPS && uceVpn) {
                    Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text("Активно прежнее VPN-подключение")
                        Text("Выключите его, чтобы применять карточки или профиль устройства.", style = MaterialTheme.typography.bodySmall)
                        Button(onClick = { engine.disconnect() }) { Text("Выключить") }
                    }
                } else if (tab == RoutingTab.APPS && (detail != 8 || device)) {
                    key(detail, device) { vpnContent(detail, device, { detail = it }) }
                } else if (!ready) Box(Modifier.fillMaxSize().padding(24.dp)) {
                    if (failure.isEmpty()) LinearProgressIndicator(Modifier.fillMaxWidth()) else Text(failure, color = MaterialTheme.colorScheme.error)
                } else when (tab) {
                    RoutingTab.APPS -> AppRoutesTab(engine, openCard, { openCard = it }, onSettings = { detail = it }) { pkg, forSites ->
                        openCard = pkg; pickPkg = pkg; pickSites = forSites; tab = RoutingTab.SERVERS }
                    RoutingTab.SCANNER -> ScannerTab(engine, onLegacySearch)
                    RoutingTab.SERVERS -> if (pickPkg.isEmpty()) ServersTab(engine)
                        else key(pickPkg, pickSites) { ServerPicker(engine, pickPkg, pickSites) { closePicker() } }
                    RoutingTab.SOURCES -> SourcesTab(engine)
                    RoutingTab.MONITOR -> MonitorTab(engine)
                    RoutingTab.SETTINGS -> UceSettingsTab(engine)
                    else -> ConnectionTab(engine, onVpn = { goApps() }) { tab = RoutingTab.SERVERS }
                }
            }
        }
    }
}

/** Чтение из базы в фоне; повторяется при изменении ключей. */
@Composable
internal fun <T> UceEngine.query(initial: T, vararg keys: Any?, block: UceEngine.() -> T): State<T> {
    val revision by revision.collectAsStateWithLifecycle()
    return produceState(initial, revision, *keys) {
        withContext(Dispatchers.IO) { runCatching { block() }.getOrNull() }?.let { value = it }
    }
}

/** Возвращает функцию подключения, которая в режиме VPN сначала запрашивает системное разрешение. */
@Composable
internal fun rememberConnector(engine: UceEngine): (UceMode, Long) -> Unit {
    val context = LocalContext.current
    var pending by remember { mutableStateOf<Long?>(null) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        val id = pending; pending = null
        if (result.resultCode == Activity.RESULT_OK && id != null) engine.connect(UceMode.VPN, id)
        else ms.contour.scope.design.toast(context, "Разрешение VPN не предоставлено")
    }
    return { mode, id ->
        if (mode == UceMode.VPN) {
            val intent = runCatching { ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(context) }.getOrNull()
            if (intent != null) { pending = id; launcher.launch(intent) } else engine.connect(mode, id)
        } else engine.connect(mode, id)
    }
}

@Composable
internal fun ChipRow(modifier: Modifier = Modifier, content: @Composable RowScope.() -> Unit) =
    Row(modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp), content = content)

@Composable
internal fun Chip(text: String, selected: Boolean, enabled: Boolean = true, onClick: () -> Unit) =
    FilterChip(selected, onClick, { Text(text, maxLines = 1) }, enabled = enabled)

/** Фоновая операция с сообщением о результате. */
@Composable
internal fun rememberIo(): (() -> String?) -> Unit {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    return { block ->
        scope.launch {
            val message = withContext(Dispatchers.IO) {
                try { block() } catch (e: IllegalArgumentException) { e.message } catch (e: Exception) { "Ошибка: ${e.javaClass.simpleName}" }
            }
            if (!message.isNullOrEmpty()) ms.contour.scope.design.toast(context, message)
        }
    }
}
