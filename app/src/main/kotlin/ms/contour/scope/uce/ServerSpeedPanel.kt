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
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import ms.contour.scope.design.SoftCard
import java.util.Locale

@Composable
internal fun ServerSpeedPanel(engine: UceEngine, server: ServerRecord) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val scan by engine.scan.collectAsStateWithLifecycle()
    var job by remember(server.id) { mutableStateOf<Job?>(null) }
    var probe by remember(server.id) { mutableStateOf<ServerSpeedProbe?>(null) }
    var result by remember(server.id) { mutableStateOf<DownloadSample?>(null) }
    var note by remember(server.id) { mutableStateOf("") }
    val running = probe != null
    DisposableEffect(server.id) {
        onDispose { probe?.cancel(); job?.cancel() }
    }
    SoftCard(modifier = Modifier.padding(vertical = 8.dp), padding = 10.dp) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Icon(Icons.Rounded.Speed, null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.primary)
            Text("Скорость скачивания", style = MaterialTheme.typography.titleSmall)
        }
        Text("Через этот сервер до Cloudflare · до 2 МБ", style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (running) LinearProgressIndicator(Modifier.fillMaxWidth().padding(vertical = 6.dp))
        result?.let { sample ->
            val rate = sample.mbps?.let { String.format(Locale.getDefault(), "%.2f Мбит/с", it) }
            if (rate != null) Text(rate, style = MaterialTheme.typography.titleLarge)
            val amount = String.format(Locale.getDefault(), "%.0f КБ", sample.bytes / 1024.0)
            val seconds = String.format(Locale.getDefault(), "%.2f с", sample.nanos / 1_000_000_000.0)
            Text("$amount за $seconds · " + when {
                rate == null -> "данных для замера мало"
                !sample.complete -> "неполный замер"
                sample.nanos < 100_000_000L -> "короткий замер, оценка приблизительная"
                else -> "по одному скачиванию"
            }, style = MaterialTheme.typography.bodySmall)
        }
        if (note.isNotEmpty()) Text(note, style = MaterialTheme.typography.bodySmall)
        if (scan.running && !running) Text("Сначала завершите проверку очереди.", style = MaterialTheme.typography.bodySmall)
        if (running) {
            OutlinedButton(onClick = { probe?.cancel(); job?.cancel(); note = "Замер отменён" }) { Text("Остановить") }
        } else {
            FilledTonalButton(enabled = !scan.running && !server.blocked && server.link.isNotBlank(), onClick = {
                result = null; note = ""
                val test = ServerSpeedProbe(context, engine)
                probe = test
                job = scope.launch {
                    try {
                        result = test.measure(server.id)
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
            }) { Text(if (result == null) "Тест скорости" else "Повторить тест") }
        }
    }
}
