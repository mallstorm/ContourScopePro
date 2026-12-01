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
    const val APPS = 0; const val VPN = 1; const val SCANNER = 2; const val SERVERS = 3
    const val SOURCES = 4; const val MONITOR = 5; const val SETTINGS = 6; const val SINGLE = 7
}

/** Кнопки внутри раздела VPN; число — индекс вкладки VpnScreen. */
private val VPN_PAGES = listOf("Главное" to 8, "Серверы" to 1, "Ротация" to 6, "Ещё" to 9)

/** «Маршрутизация»: единый центр VPN, приложений и серверов. Прокручиваются только списки внутри своих блоков. */
@Composable
fun UceScreen(onBack: () -> Unit, onLegacySearch: () -> Unit, initialTab: Int = RoutingTab.APPS, initialVpnPage: Int = 8,
              vpnContent: @Composable (Int) -> Unit) {
    val context = LocalContext.current
    val engine = remember { UceEngine.get(context) }
    var ready by remember { mutableStateOf(false) }
    var failure by remember { mutableStateOf("") }
    var tab by rememberSaveable { mutableIntStateOf(initialTab) }
    var vpnPage by rememberSaveable { mutableIntStateOf(initialVpnPage) }
    // Выбор серверов для карточки приложения: пока он открыт, «Серверы» показывают отметки.
    var pickPkg by rememberSaveable { mutableStateOf("") }
    var pickSites by rememberSaveable { mutableStateOf(false) }
    var openCard by rememberSaveable { mutableStateOf("") }
    fun closePicker() { pickPkg = ""; tab = RoutingTab.APPS }
    BackHandler(enabled = pickPkg.isNotEmpty() && tab == RoutingTab.SERVERS) { closePicker() }
    LaunchedEffect(Unit) {
        try { withContext(Dispatchers.IO) { engine.prepare() }; ready = true }
        catch (e: Exception) { failure = "Не удалось открыть базу подключений: ${e.javaClass.simpleName}" }
    }
    Column(Modifier.fillMaxSize()) {
        AppHeader("Маршрутизация", "Приложения, VPN, прокси и серверы", onBack = onBack) {
            HeaderChips(listOf("Приложения", "VPN", "Сканер", "Серверы", "Источники", "Мониторинг", "Настройки", "Один сервер"), tab, { tab = it; if (it == RoutingTab.APPS) pickPkg = "" },
                listOf(Icons.Rounded.Apps, Icons.Rounded.Shield, Icons.Rounded.Radar, Icons.Rounded.Dns, Icons.Rounded.Source,
                    Icons.Rounded.MonitorHeart, Icons.Rounded.Tune, Icons.Rounded.PowerSettingsNew))
            if (tab == RoutingTab.VPN) {
                Spacer(Modifier.height(6.dp))
                HeaderChips(VPN_PAGES.map { it.first }, VPN_PAGES.indexOfFirst { it.second == vpnPage }.takeIf { it >= 0 } ?: VPN_PAGES.lastIndex,
                    { vpnPage = VPN_PAGES[it].second })
            }
        }
        Box(Modifier.weight(1f).fillMaxWidth()) {
            // Разделы VPN не зависят от базы подключений и открываются, даже если она недоступна.
            if (tab == RoutingTab.VPN) key(vpnPage) { vpnContent(vpnPage) }
            else if (!ready) Box(Modifier.fillMaxSize().padding(24.dp)) {
                if (failure.isEmpty()) LinearProgressIndicator(Modifier.fillMaxWidth()) else Text(failure, color = MaterialTheme.colorScheme.error)
            } else when (tab) {
                RoutingTab.APPS -> AppRoutesTab(engine, openCard, { openCard = it }) { pkg, forSites ->
                    openCard = pkg; pickPkg = pkg; pickSites = forSites; tab = RoutingTab.SERVERS }
                RoutingTab.SCANNER -> ScannerTab(engine, onLegacySearch)
                RoutingTab.SERVERS -> if (pickPkg.isEmpty()) ServersTab(engine)
                    else key(pickPkg, pickSites) { ServerPicker(engine, pickPkg, pickSites) { closePicker() } }
                RoutingTab.SOURCES -> SourcesTab(engine)
                RoutingTab.MONITOR -> MonitorTab(engine)
                RoutingTab.SETTINGS -> UceSettingsTab(engine)
                else -> ConnectionTab(engine) { tab = RoutingTab.SERVERS }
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
