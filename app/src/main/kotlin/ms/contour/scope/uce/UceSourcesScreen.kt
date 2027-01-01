package ms.contour.scope.uce

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Dns
import androidx.compose.material.icons.rounded.Edit
import androidx.compose.material.icons.rounded.ExpandLess
import androidx.compose.material.icons.rounded.ExpandMore
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.copyText
import ms.contour.scope.design.tones

internal enum class SourceFilter(val title: String) {
    ALL("Все"), ENABLED("Включены"), ISSUES("С ошибками");

    fun includes(source: Source): Boolean = when (this) {
        ALL -> true
        ENABLED -> source.enabled
        ISSUES -> source.state in issueStates
    }
}

private val issueStates = setOf(SourceState.DEGRADED, SourceState.UNAVAILABLE, SourceState.QUARANTINE)

internal fun sourceHealthLabel(source: Source): String = when (source.state) {
    SourceState.DISABLED -> "Выключен"
    SourceState.QUARANTINE -> "Карантин"
    SourceState.UNAVAILABLE -> "Недоступен"
    SourceState.DEGRADED -> if (source.errors == 0) "Пустой список" else "Ошибка загрузки"
    SourceState.ACTIVE -> if (source.fetchedAt > 0) "Список загружен" else "Ещё не загружен"
}

internal fun sourceChecksLabel(source: Source): String =
    if (source.checked <= 0) "Серверы не проверены"
    else "Рабочих ${source.working} из ${source.checked} (${source.yield}%)"

private enum class SourceBatch(val title: String, val prompt: String) {
    DISABLE("Отключить недоступные", "Будут выключены источники с тремя и более ошибками подряд."),
    RESTORE("Восстановить стандартные", "Стандартные источники будут восстановлены.")
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun SourcesTab(engine: UceEngine) {
    val context = LocalContext.current
    val io = rememberIo()
    val sources by engine.query(emptyList<Source>()) { registry.all() }
    val scan by engine.scan.collectAsStateWithLifecycle()
    var filterName by rememberSaveable { mutableStateOf(SourceFilter.ALL.name) }
    var expandedId by rememberSaveable { mutableStateOf<String?>(null) }
    var edit by remember { mutableStateOf<Source?>(null) }
    var adding by rememberSaveable { mutableStateOf(false) }
    var importing by rememberSaveable { mutableStateOf(false) }
    var menu by remember { mutableStateOf(false) }
    var batch by remember { mutableStateOf<SourceBatch?>(null) }
    val enabled = sources.filter { it.enabled }
    val broken = enabled.filter { it.errors >= 3 }
    val filter = SourceFilter.valueOf(filterName)
    val visible = remember(sources, filter) { sources.filter(filter::includes) }
    fun change(block: () -> String?) = io { val message = block(); engine.changed(); message }

    LazyColumn(
        Modifier.fillMaxSize(), contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        item("overview") {
            SoftCard {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text("Источники", style = MaterialTheme.typography.titleLarge)
                        Note("Списки серверов")
                    }
                    Box {
                        IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "Действия с источниками") }
                        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                            DropdownMenuItem(text = { Text("Импортировать список") }, onClick = { menu = false; importing = true })
                            DropdownMenuItem(text = { Text("Экспортировать список") }, enabled = sources.isNotEmpty(), onClick = {
                                menu = false; copyText(context, SourceListIo.export(sources), "Список источников скопирован")
                            })
                            DropdownMenuItem(text = { Text(SourceBatch.DISABLE.title) }, enabled = broken.isNotEmpty(), onClick = {
                                menu = false; batch = SourceBatch.DISABLE
                            })
                            DropdownMenuItem(text = { Text(SourceBatch.RESTORE.title) }, onClick = { menu = false; batch = SourceBatch.RESTORE })
                        }
                    }
                }
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilledTonalButton(onClick = { adding = true }) {
                        Icon(Icons.Rounded.Add, null, Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp)); Text("Добавить")
                    }
                    Button(
                        onClick = { engine.startScan(enabled, verify = false) },
                        enabled = enabled.isNotEmpty() && !scan.running
                    ) {
                        Icon(Icons.Rounded.Refresh, null, Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp)); Text(if (scan.loading) "Загрузка…" else "Обновить списки")
                    }
                }
                if (scan.loading) {
                    LinearProgressIndicator(Modifier.fillMaxWidth().padding(top = 4.dp, bottom = 6.dp))
                    Note("Загружено списков: ${scan.sourcesDone} из ${scan.sourcesTotal}")
                }
            }
        }
        item("filters") {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                SourceFilter.entries.forEach { option ->
                    val count = sources.count(option::includes)
                    FilterChip(
                        selected = filter == option,
                        onClick = { filterName = option.name },
                        label = { Text("${option.title} · $count") }
                    )
                }
            }
        }
        if (visible.isEmpty()) item("empty") {
            SoftCard {
                Text(when (filter) {
                    SourceFilter.ALL -> "Источников пока нет"
                    SourceFilter.ENABLED -> "Нет включённых источников"
                    SourceFilter.ISSUES -> "У включённых источников нет ошибок"
                }, style = MaterialTheme.typography.titleSmall)
                Note(if (filter == SourceFilter.ALL) "Добавьте свой список или восстановите стандартные через меню." else "Другие источники видны в разделе «Все».")
            }
        }
        items(visible, key = { "source:" + it.id }) { source ->
            SourceTile(
                source, expandedId == source.id,
                onExpand = { expandedId = if (expandedId == source.id) null else source.id },
                onEdit = { edit = source },
                onToggle = { on -> change {
                    engine.registry.setEnabled(source.id, on)
                    null
                } }
            )
        }
    }

    if (adding || edit != null) SourceDialog(engine, edit, { adding = false; edit = null })
    if (importing) {
        var text by rememberSaveable { mutableStateOf("") }
        AlertDialog(onDismissRequest = { importing = false }, title = { Text("Импорт источников") },
            text = { OutlinedTextField(text, { text = it }, Modifier.fillMaxWidth().height(180.dp), placeholder = { Text("JSON из экспорта или URL, по одному в строке") }) },
            confirmButton = {
                TextButton(onClick = {
                    val value = text; importing = false
                    change { "Добавлено: ${SourceListIo.import(engine.registry, value)}" }
                }, enabled = text.isNotBlank()) { Text("Импортировать") }
            },
            dismissButton = { TextButton(onClick = { importing = false }) { Text("Отмена") } })
    }
    batch?.let { action ->
        AlertDialog(onDismissRequest = { batch = null }, title = { Text(action.title) }, text = { Text(action.prompt) },
            confirmButton = {
                TextButton(onClick = {
                    batch = null
                    change {
                        when (action) {
                            SourceBatch.DISABLE -> {
                                val failed = engine.registry.all().filter { it.enabled && it.errors >= 3 }
                                failed.forEach { engine.registry.setEnabled(it.id, false) }
                                "Отключено: ${failed.size}"
                            }
                            SourceBatch.RESTORE -> { engine.registry.restoreDefaults(); "Стандартные источники восстановлены" }
                        }
                    }
                }) { Text("Подтвердить") }
            }, dismissButton = { TextButton(onClick = { batch = null }) { Text("Отмена") } })
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun SourceTile(source: Source, expanded: Boolean, onExpand: () -> Unit, onEdit: () -> Unit, onToggle: (Boolean) -> Unit) {
    val t = tones
    val statusColor = when (source.state) {
        SourceState.QUARANTINE, SourceState.UNAVAILABLE -> t.bad
        SourceState.DEGRADED -> t.warn
        SourceState.ACTIVE -> if (source.fetchedAt > 0) t.good else MaterialTheme.colorScheme.onSurfaceVariant
        SourceState.DISABLED -> MaterialTheme.colorScheme.onSurfaceVariant
    }
    SoftCard(padding = 9.dp) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(7.dp)) {
            IconBadge(Icons.Rounded.Dns, t.info, MaterialTheme.colorScheme.surfaceContainerHigh, 30.dp)
            Column(Modifier.weight(1f).heightIn(min = 48.dp).clickable(onClick = onExpand),
                verticalArrangement = Arrangement.Center) {
                Text(source.name, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Text(source.defaultProtocol?.wire?.uppercase(java.util.Locale.ROOT) ?: "Разные протоколы",
                    style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            SourceToggle(source, onToggle)
            IconButton(onClick = onExpand) {
                Icon(if (expanded) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore,
                    if (expanded) "Свернуть сведения" else "Показать сведения")
            }
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(sourceHealthLabel(source), color = statusColor, style = MaterialTheme.typography.labelMedium)
            Text(sourceChecksLabel(source), style = MaterialTheme.typography.labelMedium)
        }
        if (expanded) {
            HorizontalDivider(Modifier.padding(vertical = 8.dp))
            Column(verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Note("Получено: ${source.received} · новых: ${source.unique}")
                Note("Добавлен: ${stamp(source.addedAt)}")
                Note("Последняя загрузка: ${stamp(source.fetchedAt)} · интервал: ${source.periodMinutes} мин")
                if (source.httpStatus > 0) Note("Ответ источника: HTTP ${source.httpStatus} · ${source.averageLoadMs} мс")
                if (source.errors > 0) Note("Следующая попытка не раньше ${stamp(source.nextFetchAt())}")
                if (source.lastError.isNotBlank()) Note(source.lastError)
                TextButton(onClick = onEdit) {
                    Icon(Icons.Rounded.Edit, null, Modifier.size(16.dp))
                    Spacer(Modifier.width(6.dp)); Text("Настроить источник")
                }
            }
        }
    }
}

/** One authoritative Boolean controls semantics, track and thumb. No animation state
 * can survive a recycled list item or a background source-statistics refresh. */
@Composable
internal fun SourceToggle(source: Source, onToggle: (Boolean) -> Unit) {
    val checked = source.enabled
    val colors = MaterialTheme.colorScheme
    Box(Modifier.size(width = 56.dp, height = 48.dp)
        .toggleable(value = checked, role = Role.Switch, onValueChange = onToggle)
        .semantics { contentDescription = "Источник ${source.name}" },
        contentAlignment = Alignment.Center) {
        Box(Modifier.size(width = 52.dp, height = 32.dp)
            .background(if (checked) colors.primary else colors.surfaceContainerHighest, CircleShape)
            .border(1.dp, if (checked) colors.primary else colors.outline, CircleShape)
            .testTag("source-track:${source.id}")) {
            Box(Modifier.align(if (checked) Alignment.CenterEnd else Alignment.CenterStart)
                .padding(horizontal = 4.dp).size(24.dp)
                .background(if (checked) colors.onPrimary else colors.onSurfaceVariant, CircleShape)
                .testTag("source-thumb:${source.id}"))
        }
    }
}

@Composable
private fun Note(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SourceDialog(engine: UceEngine, source: Source?, close: () -> Unit) {
    val io = rememberIo()
    var name by remember { mutableStateOf(source?.name.orEmpty()) }
    var url by remember { mutableStateOf(source?.url.orEmpty()) }
    var protocol by remember { mutableStateOf(source?.defaultProtocol) }
    var period by remember { mutableIntStateOf(source?.periodMinutes ?: 60) }
    val locked = source?.builtIn == true
    AlertDialog(onDismissRequest = close, title = { Text(if (source == null) "Новый источник" else "Источник") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(name, { name = it }, Modifier.fillMaxWidth(), label = { Text("Название") }, enabled = !locked, singleLine = true)
                OutlinedTextField(url, { url = it }, Modifier.fillMaxWidth(), label = { Text("Адрес списка") }, enabled = !locked, maxLines = 3)
                Picker("Период обновления: $period мин", listOf(15, 30, 60, 180, 360, 720, 1440), { "$it мин" }) { period = it }
                Picker("Строки ip:port: ${protocol?.title ?: "нет"}", listOf(null, Protocol.HTTP, Protocol.SOCKS4, Protocol.SOCKS5), { it?.title ?: "нет" }) { if (!locked) protocol = it }
                Note("Добавляйте только опубликованные для использования списки или собственные подписки.")
                if (source != null) FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AssistChip(onClick = { engine.startScan(listOf(source), verify = false); close() }, label = { Text("Загрузить") })
                    AssistChip(onClick = { engine.startScan(listOf(source)); close() }, label = { Text("Загрузить и проверить") })
                    AssistChip(onClick = { io { engine.registry.delete(source); engine.changed(); null }; close() }, label = { Text(if (locked) "Отключить" else "Удалить") })
                }
            }
        },
        confirmButton = {
            TextButton(onClick = {
                io {
                    if (source == null) engine.registry.addUser(name, url.trim(), protocol, period)
                    else if (locked) engine.registry.modify(source.id) { it.copy(periodMinutes = period) }
                    else {
                        require(SourceFetcher.validUrl(url, false)) { "Недопустимый адрес" }
                        engine.registry.modify(source.id) { it.copy(name = name, url = url.trim(), defaultProtocol = protocol, periodMinutes = period, errors = 0) }
                    }
                    engine.changed(); "Сохранено"
                }
                close()
            }) { Text("Сохранить") }
        },
        dismissButton = { TextButton(onClick = close) { Text("Закрыть") } })
}

