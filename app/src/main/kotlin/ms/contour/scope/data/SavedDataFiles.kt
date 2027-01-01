package ms.contour.scope.data

import android.content.Context
import android.text.format.Formatter
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.SaveAlt
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.design.ContourSheet
import ms.contour.scope.design.toast
import ms.contour.scope.tv.TvRecorder
import ms.contour.scope.vpn.CaptureHub
import java.io.File

internal fun savedDataFiles(context: Context, tv: Boolean): List<File> =
    if (tv) TvRecorder.recordings(context) else CaptureHub.files(File(context.filesDir, "captures"))
        .filter { it != CaptureHub.session?.file && it.length() > 0L }

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun SavedDataFiles(tv: Boolean, close: () -> Unit, analyze: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var files by remember { mutableStateOf<List<File>?>(null) }
    var selected by remember { mutableStateOf<File?>(null) }
    var busy by remember { mutableStateOf(false) }
    LaunchedEffect(tv) { files = withContext(Dispatchers.IO) { savedDataFiles(context, tv) } }
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument(if (tv) "video/mp2t" else "application/octet-stream")) { uri ->
        val file = selected
        selected = null
        if (uri != null && file != null) {
            busy = true
            scope.launch {
                val ok = withContext(Dispatchers.IO) {
                    runCatching {
                        check(savedDataFiles(context, tv).any { it.absolutePath == file.absolutePath })
                        context.contentResolver.openOutputStream(uri, "wt")!!.use { out -> file.inputStream().use { it.copyTo(out) } }
                    }.isSuccess
                }
                busy = false
                toast(context, if (ok) "Файл сохранён" else "Не удалось сохранить файл")
            }
        }
    }
    ContourSheet(onDismissRequest = { if (!busy) close() }) {
        Column(Modifier.fillMaxWidth().heightIn(max = 600.dp).padding(horizontal = 16.dp).padding(bottom = 20.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(if (tv) "Записи ТВ" else "Сетевые дампы", style = MaterialTheme.typography.titleLarge)
            if (!tv) {
                Text("Дампы могут содержать конфиденциальные данные. Сохраняйте только выбранные файлы.", style = MaterialTheme.typography.bodySmall)
                if (files.orEmpty().any { it.extension == "pcapng" }) TextButton(onClick = analyze, enabled = !busy) { Text("Анализ содержимого HTTPS") }
            }
            if (files == null || busy) LinearProgressIndicator(Modifier.fillMaxWidth())
            if (files?.isEmpty() == true) Text("Файлы больше недоступны")
            LazyColumn(Modifier.weight(1f, fill = false)) {
                items(files.orEmpty(), key = { it.absolutePath }) { file ->
                    Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(file.name, style = MaterialTheme.typography.bodyMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            Text(Formatter.formatFileSize(context, file.length()) + " · " + dateText(file.lastModified()), style = MaterialTheme.typography.labelSmall)
                            if (tv && TvRecorder.isPartial(file)) Text("Неполная запись", color = MaterialTheme.colorScheme.error)
                        }
                        IconButton(onClick = { selected = file; save.launch(file.name) }, enabled = !busy) { Icon(Icons.Rounded.SaveAlt, "Сохранить файл") }
                    }
                    HorizontalDivider()
                }
            }
            TextButton(onClick = close, enabled = !busy) { Text("Закрыть") }
        }
    }
}
