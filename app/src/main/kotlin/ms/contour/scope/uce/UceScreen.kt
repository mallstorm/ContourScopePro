package ms.contour.scope.uce

import androidx.activity.compose.BackHandler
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

/** Internal detail pages are only reachable from the card menu, never from an old profile shortcut. */
internal fun routingStart(tab: Int): Int = tab.takeIf { it in routingTabs } ?: RoutingTab.APPS

@Composable
fun UceScreen(onBack: () -> Unit, onLegacySearch: () -> Unit, initialTab: Int = RoutingTab.APPS,
              importLink: String? = null, onImportDone: () -> Unit = {}, initialServer: Long? = null,
              cardSettings: @Composable (Int) -> Unit) {
    val context = LocalContext.current
    val engine = remember { UceEngine.get(context) }
    val slot by ms.contour.scope.vpn.session.VpnSessionManager.state.collectAsStateWithLifecycle()
    val uce by engine.connections.state.collectAsStateWithLifecycle()
    val uceVpn = uce.mode == UceMode.VPN && uce.state !in setOf(ConnectionState.DISCONNECTED, ConnectionState.FAILED)
    var ready by remember { mutableStateOf(false) }
    var failure by remember { mutableStateOf("") }
    var tab by rememberSaveable(initialTab) { mutableIntStateOf(routingStart(initialTab)) }
    var savedDetail by rememberSaveable { mutableIntStateOf(8) }
    val detail = savedDetail.takeIf { it in setOf(0, 2, 5) } ?: 8
    var openedServer by rememberSaveable(initialServer) { mutableStateOf(initialServer) }
    val retiredActive = slot.owner?.family == ms.contour.scope.vpn.session.VpnFamily.HOSTS && slot.phase.occupies
    fun goApps() { tab = RoutingTab.APPS; savedDetail = 8 }
    fun closeDetail() { savedDetail = 8 }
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
    LaunchedEffect(ready, importLink) {
        if (!ready || importLink.isNullOrBlank()) return@LaunchedEffect
        val record = withContext(Dispatchers.IO) { runCatching { engine.registerRoutingLink(importLink) }.getOrNull() }
        if (record != null) {
            openedServer = record
            tab = RoutingTab.SERVERS
        } else ms.contour.scope.design.toast(context, "Не удалось распознать конфигурацию сервера")
        onImportDone()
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
            Box(Modifier.weight(1f).fillMaxWidth()) {
                if (tab == RoutingTab.APPS && detail != 8) {
                    key(detail) { cardSettings(detail) }
                } else if (!ready) Box(Modifier.fillMaxSize().padding(24.dp)) {
                    if (failure.isEmpty()) LinearProgressIndicator(Modifier.fillMaxWidth()) else Text(failure, color = MaterialTheme.colorScheme.error)
                } else when (tab) {
                    RoutingTab.APPS -> AppRoutesTab(engine, openCard, { openCard = it }, onSettings = { savedDetail = it },
                        retiredActive = retiredActive || uceVpn, onStopRetired = {
                            if (uceVpn) engine.disconnect()
                            else runCatching { ms.contour.scope.vpn.session.VpnSessionManager.stopHosts(context) }
                                .onFailure { ms.contour.scope.design.toast(context, "Не удалось остановить прежнее подключение") }
                        }) { pkg, forSites ->
                        openCard = pkg; pickPkg = pkg; pickSites = forSites; openedServer = null; tab = RoutingTab.SERVERS }
                    RoutingTab.SCANNER -> ScannerTab(engine, onLegacySearch)
                    RoutingTab.SERVERS -> if (pickPkg.isEmpty()) ServersTab(engine, openedServer) { openedServer = null }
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

/** Локальный прокси не запрашивает разрешение VPN. */
@Composable
internal fun rememberConnector(engine: UceEngine): (UceMode, Long) -> Unit {
    return { mode, id ->
        check(mode == UceMode.PROXY) { "VPN запускается только из карточек" }
        engine.connect(UceMode.PROXY, id)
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
