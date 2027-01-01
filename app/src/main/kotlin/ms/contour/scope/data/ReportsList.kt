@file:OptIn(ExperimentalLayoutApi::class)

package ms.contour.scope.data

import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import ms.contour.scope.design.whenText
import ms.contour.scope.core.ReportLog
import android.content.Context
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

private fun sizeText(b: Long): String = when {
    b >= 1_048_576 -> "%.1f МБ".format(java.util.Locale("ru"), b / 1_048_576.0)
    b >= 1024 -> "${b / 1024} КБ"
    else -> "$b Б"
}

internal fun openReport(context: Context, r: ReportLog.Entry) {
    if (r.uri.isEmpty()) { toast(context, "Файл сохранён через общий экспорт — найдите его в выбранной папке"); return }
    val mime = when (r.format.uppercase()) { "PDF" -> "application/pdf"; "HTML" -> "text/html"; "CSV" -> "text/csv"; "JSON" -> "application/json"; else -> "*/*" }
    try {
        context.startActivity(android.content.Intent(android.content.Intent.ACTION_VIEW).setDataAndType(android.net.Uri.parse(r.uri), mime).addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION or android.content.Intent.FLAG_ACTIVITY_NEW_TASK))
    } catch (e: Exception) { toast(context, "Не удалось открыть файл — возможно, он перемещён или удалён") }
}


/** Все сохранённые отчёты: открыть, поделиться ссылкой на файл, убрать запись из журнала. */
@Composable
internal fun SavedReports(onNew: () -> Unit, allowNew: Boolean = true, onChanged: () -> Unit = {}) {
    val context = LocalContext.current
    var version by remember { mutableIntStateOf(0) }
    val list = remember(version) { ReportLog.list(context) }
    var filter by remember { mutableStateOf("ALL") }
    val formats = list.map { it.format.uppercase() }.distinct().sorted()
    val effectiveFilter = filter.takeIf { it in formats } ?: "ALL"
    val shown = list.filter { effectiveFilter == "ALL" || it.format.uppercase() == effectiveFilter }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        if (allowNew) item {
            Button(onClick = onNew, Modifier.fillMaxWidth().height(44.dp)) { Icon(Icons.Rounded.Add, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Новый отчёт") }
        }
        if (formats.size > 1) item {
            Row(Modifier.fillMaxWidth().horizontalScroll(androidx.compose.foundation.rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                (listOf("ALL" to "Все") + formats.map { it to it }).forEach { (id, title) -> MiniChip(title, effectiveFilter == id) { filter = id } }
            }
        }
        if (shown.isEmpty()) item {
            EmptyState(Icons.Rounded.Description, "Сохранённых отчётов нет", "Выгрузите PDF или HTML после проверки сайта либо соберите сводный отчёт по данным приложения.")
        }
        items(shown.size) { i ->
            val r = shown[i]
            val fmt = r.format.uppercase()
            val (c, soft) = when (fmt) { "PDF" -> tones.bad to tones.badSoft; "CSV" -> tones.good to tones.goodSoft; else -> tones.info to tones.infoSoft }
            SoftCard(padding = 8.dp, onClick = { openReport(context, r) }) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    IconBadge(when (fmt) { "PDF" -> Icons.Rounded.PictureAsPdf; "CSV" -> Icons.Rounded.TableChart; else -> Icons.Rounded.Code }, c, soft, 40.dp)
                    Spacer(Modifier.width(10.dp))
                    Column(Modifier.weight(1f)) {
                        Text(r.name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(whenText(r.time) + " • " + r.source, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.padding(top = 3.dp)) { Pill(fmt, c, soft); Text(sizeText(r.size), style = MaterialTheme.typography.labelMedium) }
                    }
                    if (r.uri.isNotEmpty()) IconButton(onClick = {
                        try { context.startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("*/*").putExtra(android.content.Intent.EXTRA_STREAM, android.net.Uri.parse(r.uri)).addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION), r.name)) }
                        catch (e: Exception) { toast(context, "Не удалось поделиться") }
                    }) { Icon(Icons.Rounded.Share, "Поделиться") }
                    IconButton(onClick = { ReportLog.remove(context, r.time); version++; onChanged() }) { Icon(Icons.Rounded.DeleteOutline, "Убрать из списка", tint = tones.bad) }
                }
            }
        }
        if (list.isNotEmpty()) item { Text("Удаление убирает запись из списка; сам файл остаётся в папке, куда вы его сохранили.", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant) }
    }
}
