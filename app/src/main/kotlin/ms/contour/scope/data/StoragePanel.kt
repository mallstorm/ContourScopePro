package ms.contour.scope.data

import android.text.format.Formatter
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Storage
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
import ms.contour.scope.design.ConfirmDialog
import ms.contour.scope.design.ContourSheet

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun StoragePanel(onDismiss: () -> Unit) {
    val context = LocalContext.current
    val app = context.applicationContext
    val scope = rememberCoroutineScope()
    var snapshot by remember { mutableStateOf<LocalStorage.Snapshot?>(null) }
    var selected by remember { mutableStateOf<Set<String>>(emptySet()) }
    var confirm by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(true) }
    fun bytes(value: Long) = Formatter.formatFileSize(context, value)
    suspend fun refresh() {
        snapshot = withContext(Dispatchers.IO) { LocalStorage.inspect(app) }
        selected = selected.intersect(snapshot!!.recordings.map { it.id }.toSet())
    }
    LaunchedEffect(Unit) { refresh(); busy = false }
    val report = snapshot
    val removable = report?.recordings?.filter { it.id in selected }.orEmpty()
    ContourSheet(onDismissRequest = { if (!busy) onDismiss() }) {
        Column(Modifier.fillMaxWidth().heightIn(max = 650.dp).padding(horizontal = 20.dp).padding(bottom = 24.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Icon(Icons.Rounded.Storage, contentDescription = null)
                Text("Хранилище", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
                TextButton(onClick = { scope.launch { busy = true; refresh(); busy = false } }, enabled = !busy) {
                    Text("Обновить")
                }
            }
            if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
            if (status.isNotEmpty()) Text(status, style = MaterialTheme.typography.bodySmall)
            if (report != null) {
                LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    item {
                        Text("Учтено: " + bytes(report.visibleBytes), style = MaterialTheme.typography.titleMedium)
                        Text("Только известные каталоги. Размер APK, остальное занятое место и данные других приложений не входят.",
                            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    items(report.categories.filter { it.files > 0 || it.partial }, key = { it.name }) { item ->
                        Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                            Text(item.name, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
                            Text((if (item.partial) "≥ " else "") + bytes(item.bytes),
                                style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
                        }
                        HorizontalDivider()
                    }
                    if (report.categories.any { it.name == "Записи ТВ" && it.files > 0 }) item {
                        Text("Очистка", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 8.dp))
                        Text("Можно удалять только выбранные ТВ-записи старше суток. Текущие записи, дампы, базы, кэш и история не удаляются.",
                            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        if (report.recordingListLimited) Text("Показан ограниченный список. После удаления обновите список.",
                            style = MaterialTheme.typography.bodySmall)
                        if (report.recordings.isEmpty()) Text("Нет ТВ-записей, доступных для удаления.",
                            style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(vertical = 8.dp))
                    }
                    items(report.recordings, key = { it.id }) { file ->
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                            Checkbox(checked = file.id in selected, onCheckedChange = {
                                selected = if (it) selected + file.id else selected - file.id
                            }, enabled = !busy)
                            Column(Modifier.weight(1f)) {
                                Text(file.name, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
                                Text(bytes(file.bytes) + " · " + dateText(file.modified), style = MaterialTheme.typography.labelSmall)
                            }
                        }
                    }
                }
                if (removable.isNotEmpty()) OutlinedButton(onClick = { confirm = true }, enabled = !busy,
                    modifier = Modifier.fillMaxWidth()) {
                    Text("Удалить выбранные: ${removable.size} · ${bytes(removable.sumOf { it.bytes })}")
                }
            }
        }
        if (confirm && removable.isNotEmpty()) {
            ConfirmDialog("Удалить выбранные ТВ-записи?",
                "Будет удалено до ${removable.size} файлов (${bytes(removable.sumOf { it.bytes })}). Вернуть их нельзя.",
                "Удалить", { confirm = false }) {
                confirm = false
                val list = removable
                scope.launch {
                    busy = true
                    val result = withContext(Dispatchers.IO) { LocalStorage.remove(app, list) }
                    selected = emptySet()
                    status = "Удалено: ${result.deleted}. Пропущено: ${result.skipped}."
                    refresh()
                    busy = false
                }
            }
        }
    }
}
