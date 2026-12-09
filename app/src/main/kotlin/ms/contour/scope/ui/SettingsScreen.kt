@file:OptIn(ExperimentalMaterial3Api::class)

package ms.contour.scope.ui

import ms.contour.scope.net.ScanTuningControls
import ms.contour.scope.design.AppSlider
import ms.contour.scope.design.HueSlider
import ms.contour.scope.design.ShadeSlider
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.ThemePrefs
import ms.contour.scope.design.UiPrefs
import ms.contour.scope.design.toast
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.Settings
import android.text.format.Formatter
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import ms.contour.scope.BackupManager
import ms.contour.scope.ScannerEngine
import ms.contour.scope.SettingsStore
import kotlin.math.roundToInt

/** Выбор оформления: 0 — как в системе, 1 — светлое, 2 — тёмное, 3 — жёлтое. */

@Composable
fun SettingsScreen() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var timeout by remember { mutableFloatStateOf(SettingsStore.scannerTimeoutMs(context).toFloat()) }
    var detect by remember { mutableStateOf(SettingsStore.scannerDetectServices(context)) }
    var confirmLarge by remember { mutableStateOf(SettingsStore.confirmLargeTasks(context)) }
    var summary by remember { mutableStateOf("") }
    var pending by remember { mutableStateOf<JSONObject?>(null) }
    var busy by remember { mutableStateOf(false) }
    var exportPreview by remember { mutableStateOf<BackupManager.PreparedBackup?>(null) }
    var awaitingExport by remember { mutableStateOf<BackupManager.PreparedBackup?>(null) }
    fun saveScanner() = SettingsStore.saveScanner(context, timeout.roundToInt(), SettingsStore.scannerConcurrency(context), detect, confirmLarge)
    fun refresh() = scope.launch { summary = withContext(Dispatchers.IO) { try { BackupManager.currentSummary(context) } catch (e: Exception) { "" } } }
    LaunchedEffect(Unit) { refresh() }

    val export = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri: Uri? ->
        val prepared = awaitingExport
        awaitingExport = null
        if (uri == null) {
            busy = false
        } else if (prepared == null) {
            // The process may have been restarted while Android's file picker was open.
            busy = false
            toast(context, "Копия не записана. Подготовьте её заново.")
        } else scope.launch {
            try {
                withContext(Dispatchers.IO) { prepared.saveTo(context, uri) }
                toast(context, "Копия сохранена")
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                toast(context, "Не удалось записать копию. Выберите другое место.")
            } finally {
                busy = false
            }
        }
    }
    val restore = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) scope.launch {
            busy = true
            try {
                pending = withContext(Dispatchers.IO) { BackupManager.readBackup(context, uri) }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                toast(context, "Не удалось прочитать копию. Нужен JSON приложения размером до 64 МиБ.")
            } finally {
                busy = false
            }
        }
    }

    fun prepareExport() = scope.launch {
        busy = true
        try {
            exportPreview = withContext(Dispatchers.IO) { BackupManager.prepareExport(context) }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            toast(context, "Не удалось подготовить копию. Проверьте объём данных (лимит 64 МиБ).")
        } finally {
            busy = false
        }
    }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 12.dp).padding(bottom = 28.dp)) {
        SectionTitle("Оформление")
        SoftCard {
            var hue by remember { mutableFloatStateOf(ThemePrefs.hue) }
            LaunchedEffect(ThemePrefs.hue) { hue = ThemePrefs.hue }
            Text("Оттенок", style = MaterialTheme.typography.titleSmall)
            Text("Цвет оформления плавно переходит от красного к жёлтому, зелёному, бирюзовому, синему и пурпурному.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            HueSlider(value = hue, onValueChange = { hue = it; ThemePrefs.setHue(context, it, save = false) }, onValueChangeFinished = { ThemePrefs.setHue(context, hue) })
            var shade by remember { mutableFloatStateOf(ThemePrefs.shade) }
            LaunchedEffect(ThemePrefs.shade) { shade = ThemePrefs.shade }
            Text("Фон", Modifier.padding(top = 10.dp), style = MaterialTheme.typography.titleSmall)
            Text("Влево — тёмный фон, вправо — светлый.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            ShadeSlider(hue = hue, value = shade, onValueChange = { shade = it; ThemePrefs.setShade(context, it, save = false) }, onValueChangeFinished = { ThemePrefs.setShade(context, shade) })
            // Во время перетаскивания масштаб не меняем (иначе ползунок «убегает» из-под пальца): применяем при отпускании.
            var pending by remember { mutableFloatStateOf(UiPrefs.scale) }
            LaunchedEffect(UiPrefs.scale) { pending = UiPrefs.scale }
            Row(Modifier.padding(top = 10.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Масштаб интерфейса", style = MaterialTheme.typography.titleSmall)
                    Text("Размер элементов и отступов; текст не меняется. Меньше — плотнее, больше — крупнее.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                Text(String.format(java.util.Locale.US, "%.2f", pending), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
            }
            AppSlider(value = pending, onValueChange = { pending = it }, onValueChangeFinished = { UiPrefs.set(context, pending) }, valueRange = UiPrefs.MIN..UiPrefs.MAX, steps = 7)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("${String.format(java.util.Locale.US, "%.2f", UiPrefs.MIN)}", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.weight(1f))
                TextButton(onClick = { UiPrefs.set(context, UiPrefs.DEFAULT) }, contentPadding = PaddingValues(horizontal = 8.dp), modifier = Modifier.height(28.dp)) { Text("Сбросить (${String.format(java.util.Locale.US, "%.2f", UiPrefs.DEFAULT)})") }
                Text(String.format(java.util.Locale.US, "%.2f", UiPrefs.MAX), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.weight(1f), textAlign = androidx.compose.ui.text.style.TextAlign.End)
            }
        }

        SectionTitle("Проверка сети")
        SoftCard {
            Text("Сколько ждать ответа: ${timeout.roundToInt()} мс", style = MaterialTheme.typography.bodyMedium)
            Text("Больше — надёжнее на медленных сетях, но дольше", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            AppSlider(value = timeout, onValueChange = { timeout = it }, onValueChangeFinished = { saveScanner() },
                valueRange = ScannerEngine.MIN_TIMEOUT_MS.toFloat()..ScannerEngine.MAX_TIMEOUT_MS.toFloat())
            ScanTuningControls()
            SwitchRow("Определять, что за сервис", "По безопасным признакам в ответе", detect) { detect = it; saveScanner() }
            SwitchRow("Спрашивать перед большой проверкой", "Если адресов и портов очень много", confirmLarge) { confirmLarge = it; saveScanner() }
        }

        SectionTitle("Резервная копия")
        Text("Копия включает ТВ-каталог и избранное. Пароли и токены из ссылок удаляются: после переноса потребуется повторный вход.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        SoftCard {
            if (summary.isNotEmpty()) Text(summary, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(bottom = 10.dp))
            Text("В копию попадают проекты, история, плейлисты, подключения и настройки. Пароли и ключи доступа в неё не входят.", style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(bottom = 10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { prepareExport() }, enabled = !busy, modifier = Modifier.weight(1f)) { Icon(Icons.Rounded.Save, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Подготовить") }
                OutlinedButton(onClick = { restore.launch(arrayOf("application/json", "*/*")) }, enabled = !busy, modifier = Modifier.weight(1f)) { Text("Восстановить") }
            }
        }

        SectionTitle("Прочее")
        SoftCard {
            TextButton(onClick = {
                context.getSharedPreferences("protocol_router_preferences", Context.MODE_PRIVATE).edit().clear().apply()
                toast(context, "Выбор приложений сброшен")
            }) { Text("Сбросить выбор «чем открывать» для устройств") }
            TextButton(onClick = {
                try { context.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + context.packageName))) } catch (e: Exception) { }
            }) { Text("Разрешения и уведомления в системе") }
        }
        val version = try { context.packageManager.getPackageInfo(context.packageName, 0).versionName } catch (e: Exception) { "" }
        Text("Contour Scope Pro $version · формат копии ${BackupManager.SCHEMA_VERSION}", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.fillMaxWidth().padding(top = 20.dp), textAlign = androidx.compose.ui.text.style.TextAlign.Center)
    }

    exportPreview?.let { prepared ->
        val bytes = prepared.sizeBytes
        val size = Formatter.formatFileSize(context, bytes)
        BackupConfirmDialog(
            "Сохранить резервную копию?",
            "Формат JSON · $size ($bytes байт)\n\n${prepared.preview}",
            "Выбрать файл",
            { exportPreview = null }
        ) {
            awaitingExport = prepared
            exportPreview = null
            busy = true
            try {
                export.launch(BackupManager.suggestedFileName())
            } catch (_: Exception) {
                awaitingExport = null
                busy = false
                toast(context, "Не удалось открыть выбор файла.")
            }
        }
    }

    pending?.let { backup ->
        val about = remember(backup) { try { BackupManager.describe(backup) } catch (e: Exception) { "" } }
        BackupConfirmDialog("Восстановить из копии?", "$about\n\nТекущие данные будут заменены.", "Восстановить", { pending = null }) {
            pending = null
            scope.launch {
                busy = true
                try {
                    withContext(Dispatchers.IO) { BackupManager.restore(context, backup) }
                    ThemePrefs.load(context); UiPrefs.load(context); refresh()
                    toast(context, "Данные восстановлены")
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    toast(context, "Не удалось восстановить данные")
                } finally {
                    busy = false
                }
            }
        }
    }
}

@Composable
private fun BackupConfirmDialog(
    title: String, details: String, confirmLabel: String,
    onDismiss: () -> Unit, onConfirm: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = { Text(details, Modifier.heightIn(max = 320.dp).verticalScroll(rememberScrollState())) },
        confirmButton = { TextButton(onClick = onConfirm) { Text(confirmLabel) } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Отмена") } }
    )
}

@Composable
private fun SwitchRow(title: String, text: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyMedium)
            Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = checked, onCheckedChange = onChange)
    }
}
