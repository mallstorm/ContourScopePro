package ms.contour.scope.uce

import ms.contour.scope.design.SheetHeading
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Shield
import ms.contour.scope.design.ContourSheet
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay

/** Выбранные узлы добавляются к запрещённым: порядок сохраняется, повторы и лишнее отбрасываются. */
internal fun AppRoute.withBlocked(hosts: Collection<String>): AppRoute =
    copy(blocked = (blocked + hosts).mapNotNull { AdDomains.normalize(it) }.distinct().take(AppRoutes.MAX_SITES))

/**
 * Реклама и слежка приложений карточки: узлы, к которым они обращались, и подсказка, что из этого похоже на рекламу.
 * Блокируется только отмеченное пользователем; изменение действует после «Применить».
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun AdsSheet(card: AppRoute, live: Boolean, onDismiss: () -> Unit, onSave: (AppRoute) -> Unit) {
    val context = androidx.compose.ui.platform.LocalContext.current
    var seen by remember(card.id) { mutableStateOf(AppDomains.snapshot(card.id)) }
    var picked by remember(card.id) { mutableStateOf(emptySet<String>()) }
    var all by remember(card.id) { mutableStateOf(false) }
    LaunchedEffect(card.id) { AppDomains.attach(context); while (true) { seen = AppDomains.snapshot(card.id); delay(1500) } }
    val blocked = card.blocked.toSet()
    val fresh = seen.filter { it.host !in blocked && !blocked.any { b -> it.host.endsWith(".$b") } }
    val suspects = fresh.filter { AdDomains.classify(it.host) != null }
    val others = fresh - suspects.toSet()
    ContourSheet(onDismissRequest = onDismiss, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().fillMaxHeight(0.85f).padding(horizontal = 16.dp).padding(bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            SheetHeading("Реклама и слежка", card.title, Icons.Rounded.Shield, onDismiss)
            Text("Здесь узлы, к которым приложение обращалось через туннель. Отметьте лишние и заблокируйте: эти узлы и их поддомены перестанут открываться. Блокируется только то, что вы отметили.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (!live) Text("Включите маршруты, поработайте с приложением (например, посмотрите пару роликов) и вернитесь сюда.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.primary)
            LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                if (card.blocked.isNotEmpty()) {
                    item { Text("Заблокировано (${card.blocked.size})", Modifier.padding(top = 4.dp), style = MaterialTheme.typography.titleSmall) }
                    items(card.blocked, key = { "b$it" }) { host ->
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                            Text(host, Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium)
                            TextButton(onClick = { onSave(card.copy(blocked = card.blocked - host)) }) { Text("Разрешить") }
                        }
                    }
                }
                item {
                    Text(if (suspects.isEmpty()) "Похожих на рекламу узлов пока не видно" else "Похоже на рекламу и слежку (${suspects.size})",
                        Modifier.padding(top = 8.dp), style = MaterialTheme.typography.titleSmall)
                }
                items(suspects, key = { "s${it.host}" }) { HostRow(it, picked, true) { host -> picked = if (host in picked) picked - host else picked + host } }
                if (others.isNotEmpty()) {
                    item {
                        Row(Modifier.fillMaxWidth().clickable { all = !all }.padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text("Остальные обращения (${others.size})", Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
                            Text(if (all) "Скрыть" else "Показать", color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
                        }
                    }
                    if (all) items(others, key = { "o${it.host}" }) { HostRow(it, picked, false) { host -> picked = if (host in picked) picked - host else picked + host } }
                }
            }
            Text("Если приложение сломалось, откройте эту страницу и нажмите «Разрешить» у нужного узла.", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = { AppDomains.clear(card.id); seen = emptyList(); picked = emptySet() }, enabled = seen.isNotEmpty()) { Text("Очистить") }
                OutlinedButton(onClick = { picked = suspects.map { it.host }.toSet() }, enabled = suspects.isNotEmpty(), modifier = Modifier.weight(1f)) { Text("Все похожие") }
                Button(onClick = { onSave(card.withBlocked(picked)); picked = emptySet() }, enabled = picked.isNotEmpty(), modifier = Modifier.weight(1f)) { Text("Заблокировать (${picked.size})") }
            }
        }
    }
}

@Composable
private fun HostRow(seen: AppDomains.Seen, picked: Set<String>, suspect: Boolean, toggle: (String) -> Unit) {
    val kind = AdDomains.classify(seen.host)
    val essential = AdDomains.essential(seen.host)
    Row(Modifier.fillMaxWidth().clickable(enabled = !essential) { toggle(seen.host) }, verticalAlignment = Alignment.CenterVertically) {
        Checkbox(seen.host in picked, { toggle(seen.host) }, enabled = !essential)
        Column(Modifier.weight(1f)) {
            Text(seen.host, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium)
            Text(listOfNotNull(kind?.title, if (essential) "нужен приложению, блокировать нельзя" else null, "соединений: ${seen.count}").joinToString(" · "),
                style = MaterialTheme.typography.labelSmall, color = if (suspect) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
