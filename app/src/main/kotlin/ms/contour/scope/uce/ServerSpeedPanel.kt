package ms.contour.scope.uce

import androidx.compose.foundation.layout.*
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Speed
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.design.SoftCard
import java.util.Locale

@Composable
internal fun ServerSpeedPanel(engine: UceEngine, server: ServerRecord) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val scan by engine.scan.collectAsStateWithLifecycle()
    var job by remember(server.id) { mutableStateOf<Job?>(null) }
    var probe by remember(server.id) { mutableStateOf<ServerSpeedProbe?>(null) }
    var samples by remember(server.id) { mutableStateOf(emptyList<DownloadSample>()) }
    var loaded by remember(server.id) { mutableStateOf(false) }
    var showHistory by remember(server.id) { mutableStateOf(false) }
    var note by remember(server.id) { mutableStateOf("") }
    val running = probe != null
    LaunchedEffect(server.id) {
        samples = withContext(Dispatchers.IO) { ServerSpeedHistory.latest(context, server.id) }
        loaded = true
    }
    DisposableEffect(server.id) {
        onDispose { probe?.cancel(); job?.cancel() }
    }
    SoftCard(modifier = Modifier.padding(vertical = 8.dp), padding = 10.dp) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Icon(Icons.Rounded.Speed, null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.primary)
            Text("Скорость скачивания", style = MaterialTheme.typography.titleSmall)
        }
        Text("Через этот сервер до Cloudflare · до 2 МиБ", style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (running) LinearProgressIndicator(Modifier.fillMaxWidth().padding(vertical = 6.dp))
        Text("Отдельно от проверки доступности и задержки", style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        samples.firstOrNull()?.let { SpeedSampleRow(it, latest = true) }
        if (samples.size > 1) {
            TextButton(onClick = { showHistory = !showHistory }) {
                Text(if (showHistory) "Скрыть прошлые замеры" else "Прошлые замеры скорости")
            }
            if (showHistory) samples.drop(1).forEach { SpeedSampleRow(it, latest = false) }
        }
        if (note.isNotEmpty()) Text(note, style = MaterialTheme.typography.bodySmall)
        if (scan.running && !running) Text("Сначала завершите проверку очереди.", style = MaterialTheme.typography.bodySmall)
        if (running) {
            OutlinedButton(onClick = { probe?.cancel(); job?.cancel(); note = "Замер отменён" }) { Text("Остановить") }
        } else {
            FilledTonalButton(enabled = loaded && !scan.running && !server.blocked && server.link.isNotBlank(), onClick = {
                note = ""
                val test = ServerSpeedProbe(context, engine)
                probe = test
                job = scope.launch {
                    try {
                        val measured = test.measure(server.id)
                        samples = withContext(Dispatchers.IO) { ServerSpeedHistory.record(context, server.id, measured) }
                    } catch (cancel: CancellationException) {
                        throw cancel
                    } catch (error: SpeedProbeError) {
                        note = error.message ?: "Замер не завершён"
                    } catch (_: Exception) {
                        note = "Замер не завершён"
                    } finally {
                        if (probe === test) { probe = null; job = null }
                    }
                }
            }) { Text(if (samples.isEmpty()) "Тест скорости" else "Повторить тест") }
        }
    }
}


@Composable
private fun SpeedSampleRow(sample: DownloadSample, latest: Boolean) {
    val locale = Locale.getDefault()
    val rate = sample.mbps?.let { String.format(locale, "%.2f Мбит/с", it) }
    val shape = if (latest) MaterialTheme.typography.titleLarge else MaterialTheme.typography.bodyMedium
    if (rate != null) Text(rate, style = shape)
    val amount = String.format(locale, "%,d байт", sample.bytes)
    val seconds = String.format(locale, "%.2f с", sample.nanos / 1_000_000_000.0)
    val state = when (sample.end) {
        DownloadEnd.TIMEOUT -> "неполный замер: тайм-аут"
        DownloadEnd.EARLY_EOF -> "неполный замер: передача оборвалась"
        DownloadEnd.COMPLETE -> if (sample.nanos < 100_000_000L) "полный, но очень короткий замер" else "полный замер"
    }
    Text("${stamp(sample.measuredAt)} · $amount за $seconds", style = MaterialTheme.typography.bodySmall)
    Text(state + when {
        rate == null -> " · скорость не определена"
        !sample.complete || sample.nanos < 100_000_000L -> " · скорость приблизительная"
        else -> ""
    }, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}
