package pro.sitescope.app.uce

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import pro.sitescope.app.ui.ToolActivity
import pro.sitescope.app.ui.toast
import pro.sitescope.app.vpn.CaptureHub
import pro.sitescope.app.vpn.Mitm
import pro.sitescope.app.vpn.TlsInspectorHub
import java.io.File

private fun bytes(value: Long) = when {
    value < 1024 -> "$value Б"
    value < 1_048_576 -> "${value / 1024} КБ"
    else -> "%.1f МБ".format(value / 1_048_576.0)
}

@Composable
internal fun RecordButton(context: Context, recording: AppRecording) {
    if (recording.active) Button(onClick = { AppRouteService.command(context, AppRouteService.ACTION_RECORD_STOP) }, modifier = Modifier.fillMaxWidth(),
        colors = ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.error)) {
        Icon(Icons.Rounded.Stop, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp))
        Text("Остановить запись · ${recording.written} пак. · ${bytes(recording.bytes)}", maxLines = 1, overflow = TextOverflow.Ellipsis)
    } else OutlinedButton(onClick = { AppRouteService.command(context, AppRouteService.ACTION_RECORD_START) }, modifier = Modifier.fillMaxWidth()) {
        Icon(Icons.Rounded.FiberManualRecord, null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.error); Spacer(Modifier.width(6.dp))
        Text("Начать запись")
    }
}

/** Запись сессий туннеля карточек: управление, сертификат расшифровки, TLS-инспектор и файлы. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun RecordsSheet(state: AppRoutesState, routes: List<AppRoute>, certificateMissing: Boolean, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val directory = remember { File(context.filesDir, "captures") }
    var files by remember { mutableStateOf(emptyList<File>()) }
    var inspector by remember { mutableStateOf(TlsInspectorHub.isEnabled()) }
    var saving by remember { mutableStateOf<File?>(null) }
    var deleting by remember { mutableStateOf<File?>(null) }
    var note by remember { mutableStateOf("") }
    LaunchedEffect(Unit) {
        while (true) {
            files = withContext(Dispatchers.IO) { CaptureHub.files(directory).filter { it.extension == "pcapng" } }
            inspector = TlsInspectorHub.isEnabled()
            delay(1000)
        }
    }
    fun write(target: Uri, source: () -> File, done: String) = scope.launch {
        val ok = withContext(Dispatchers.IO) {
            runCatching { context.contentResolver.openOutputStream(target)!!.use { out -> source().inputStream().use { it.copyTo(out) } } }.isSuccess
        }
        toast(context, if (ok) done else "Не удалось сохранить файл")
    }
    val saveFile = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val file = saving
        if (uri != null && file != null) write(uri, { file }, "Файл сохранён")
        saving = null
    }
    val saveCertificate = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/x-x509-ca-cert")) { uri ->
        if (uri != null) write(uri, { Mitm.ensureCa(context) }, "Сертификат сохранён. Установите его в настройках как «Сертификат ЦС»")
    }
    fun open(screen: String) = context.startActivity(Intent(context, ToolActivity::class.java).putExtra("screen", screen))
    val on = state.phase == AppRoutesPhase.ON

    ModalBottomSheet(onDismissRequest = onDismiss) {
        LazyColumn(Modifier.fillMaxWidth().heightIn(max = 560.dp).padding(horizontal = 16.dp).padding(bottom = 16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)) {
            item {
                Text("Запись и расшифровка", style = MaterialTheme.typography.titleMedium)
                val recorded = routes.filter { it.enabled && it.record }
                Text(when {
                    recorded.isEmpty() -> "Включите «Запись» в карточках нужных приложений и нажмите «Применить»"
                    !on -> "Будут записаны: ${recorded.joinToString { it.label }}. Сначала включите маршруты"
                    !state.tapped -> "Нажмите «Применить», чтобы подключить запись"
                    else -> "Записываются: ${recorded.joinToString { it.label }}. DNS — только их: запрос попадает в файл, если приложение затем подключилось по полученному адресу или Android показывает, что запрос его"
                }, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (on && state.tapped && (recorded.isNotEmpty() || state.recording.active)) RecordButton(context, state.recording)
                if (CaptureHub.converting) LinearProgressIndicator(Modifier.fillMaxWidth())
            }
            if (routes.any { it.enabled && it.decrypt }) item {
                if (certificateMissing) {
                    Text("Сертификат для расшифровки не установлен", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.error)
                    Text("Сохраните файл, затем: Настройки → Шифрование и учётные данные → Установить сертификат → Сертификат ЦС.", style = MaterialTheme.typography.bodySmall)
                    ChipRow {
                        AssistChip(onClick = { saveCertificate.launch("sitescope-ca.crt") }, label = { Text("Сохранить файл") })
                        AssistChip(onClick = { runCatching { context.startActivity(Intent(Settings.ACTION_SECURITY_SETTINGS)) } }, label = { Text("Настройки") })
                        AssistChip(onClick = {
                            scope.launch {
                                val d = withContext(Dispatchers.IO) { Mitm.diagnose(context) }
                                note = when {
                                    d.installed -> "Сертификат найден"
                                    d.staleSameName -> "Установлен старый сертификат SiteScope. Удалите его и установите свежий файл"
                                    d.error.isNotEmpty() -> d.error
                                    else -> "Сертификат не найден среди пользовательских ЦС"
                                }
                            }
                        }, label = { Text("Проверить") })
                    }
                    if (note.isNotEmpty()) Text(note, style = MaterialTheme.typography.bodySmall)
                } else Text("Сертификат SiteScope установлен", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary)
                Text("Расшифровываются приложения, которые доверяют пользовательским сертификатам (обычно браузеры). Остальные с расшифровкой не соединятся — выключите её в их карточке.",
                    style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            }
            item {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("TLS-инспектор", Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
                    TextButton(onClick = { onDismiss(); open("tls-inspector") }) { Text("Открыть") }
                    Switch(inspector, { v ->
                        inspector = v
                        AppRouteService.command(context, if (v) AppRouteService.ACTION_INSPECTOR_START else AppRouteService.ACTION_INSPECTOR_STOP)
                    }, enabled = on)
                }
                if (on && !state.tapped) Text("Включение инспектора на секунду перезапустит туннель.", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            }
            item {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Файлы (${files.size})", Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
                    if (files.isNotEmpty()) TextButton(onClick = { onDismiss(); open("https-content") }) { Text("Что внутри") }
                }
                Text("Файл с ключами открывает всё переданное, включая пароли и данные входа. Не передавайте его посторонним.",
                    style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            }
            items(files.take(40), key = { it.name }) { file ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(file.name, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(bytes(file.length()) + if (file.name.contains("-tls.")) " · с ключами TLS" else "",
                            style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
                    }
                    IconButton(onClick = { saving = file; saveFile.launch(file.name) }) { Icon(Icons.Rounded.SaveAlt, "Сохранить") }
                    IconButton(onClick = { deleting = file }) { Icon(Icons.Rounded.DeleteOutline, "Удалить", tint = MaterialTheme.colorScheme.error) }
                }
            }
        }
    }
    deleting?.let { file ->
        AlertDialog(onDismissRequest = { deleting = null }, title = { Text("Удалить запись?") }, text = { Text(file.name) },
            confirmButton = { TextButton(onClick = { file.delete(); files = files - file; deleting = null }) { Text("Удалить") } },
            dismissButton = { TextButton(onClick = { deleting = null }) { Text("Отмена") } })
    }
}

/** Сайты, которые идут не так, как всё приложение: например, открываются только из Европы. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun SitesSheet(card: AppRoute, server: ServerRecord?, onDismiss: () -> Unit, onSave: (AppRoute) -> Unit, onPick: (AppRoute) -> Unit) {
    var text by remember(card.pkg) { mutableStateOf(card.sites.joinToString("\n")) }
    var via by remember(card.pkg) { mutableStateOf(card.siteServer) }
    fun edited(target: Long = via) = card.copy(sites = AppRoutes.parseSites(text), siteServer = target)
    ModalBottomSheet(onDismissRequest = onDismiss) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Сайты по другому пути · ${card.label}", style = MaterialTheme.typography.titleMedium)
            Text("Например, сайт открывается только из Европы: впишите его и выберите европейский сервер. Поддомены входят.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedTextField(text, { text = it.take(6000) }, Modifier.fillMaxWidth(), minLines = 3, maxLines = 6, label = { Text("Домены, по одному в строке") })
            ChipRow {
                if (!card.direct) Chip("Напрямую", via == AppRoutes.DIRECT) { via = AppRoutes.DIRECT }
                AssistChip(onClick = { onPick(edited()) }, label = { Text(if (via > 0) "Другой сервер" else "Через сервер…") })
            }
            Text(when {
                via == AppRoutes.DIRECT && !card.direct -> "Эти сайты пойдут напрямую, с вашим IP"
                via > 0 -> "Сервер: " + (server?.takeIf { it.id == via }?.let { "${flag(it.country)} ${it.protocol.title} · ${it.endpoint}" } ?: "удалён из базы")
                else -> "Путь для этих сайтов не выбран"
            }, style = MaterialTheme.typography.bodyMedium)
            Text("Сайт определяется по имени в HTTP или TLS-соединении. Если имя скрыто, он пойдёт как всё приложение.",
                style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            Button(onClick = { onSave(edited()); onDismiss() }, modifier = Modifier.fillMaxWidth()) { Text("Сохранить") }
        }
    }
}
