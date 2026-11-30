package pro.sitescope.app.uce

import android.app.Activity
import android.net.VpnService
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import pro.sitescope.app.ui.AppHeader
import pro.sitescope.app.ui.HeaderChips

/** Центр подключений: семь разделов; прокручиваются только списки внутри своих блоков. */
@Composable
fun UceScreen(onBack: () -> Unit, onLegacySearch: () -> Unit) {
    val context = LocalContext.current
    val engine = remember { UceEngine.get(context) }
    var ready by remember { mutableStateOf(false) }
    var failure by remember { mutableStateOf("") }
    var tab by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) {
        try { withContext(Dispatchers.IO) { engine.prepare() }; ready = true }
        catch (e: Exception) { failure = "Не удалось открыть базу подключений: ${e.javaClass.simpleName}" }
    }
    Column(Modifier.fillMaxSize()) {
        AppHeader("Центр подключений", "Прокси и VPN: поиск, проверка, подключение", onBack = onBack) {
            HeaderChips(listOf("Приложения", "Сканер", "Серверы", "Источники", "Мониторинг", "Настройки", "Один сервер"), tab, { tab = it },
                listOf(Icons.Rounded.Apps, Icons.Rounded.Radar, Icons.Rounded.Dns, Icons.Rounded.Source, Icons.Rounded.MonitorHeart, Icons.Rounded.Tune, Icons.Rounded.PowerSettingsNew))
        }
        if (!ready) Box(Modifier.fillMaxSize().padding(24.dp)) {
            if (failure.isEmpty()) LinearProgressIndicator(Modifier.fillMaxWidth()) else Text(failure, color = MaterialTheme.colorScheme.error)
        } else Box(Modifier.weight(1f).fillMaxWidth()) {
            when (tab) {
                0 -> AppRoutesTab(engine) { tab = 2 }
                1 -> ScannerTab(engine, onLegacySearch)
                2 -> ServersTab(engine)
                3 -> SourcesTab(engine)
                4 -> MonitorTab(engine)
                5 -> UceSettingsTab(engine)
                else -> ConnectionTab(engine) { tab = 2 }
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
        else pro.sitescope.app.ui.toast(context, "Разрешение VPN не предоставлено")
    }
    return { mode, id ->
        if (mode == UceMode.VPN) {
            val intent = runCatching { VpnService.prepare(context) }.getOrNull()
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
            if (!message.isNullOrEmpty()) pro.sitescope.app.ui.toast(context, message)
        }
    }
}
