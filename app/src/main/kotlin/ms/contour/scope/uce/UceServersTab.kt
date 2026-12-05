package ms.contour.scope.uce

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.draw.clip
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextAlign
import ms.contour.scope.design.BigField
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch
import ms.contour.scope.design.InfoRow
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.copyText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones

private const val PAGE = 100

@Composable
internal fun ServersTab(engine: UceEngine, initialServer: Long? = null, onInitialShown: () -> Unit = {}) {
    val io = rememberIo()
    var category by remember { mutableStateOf(Category.ALL) }
    var sort by remember { mutableStateOf(SortOrder.SCORE) }
    var search by remember { mutableStateOf("") }
    var page by remember { mutableIntStateOf(0) }
    var selected by remember { mutableStateOf(setOf<Long>()) }
    var details by remember { mutableStateOf<Long?>(null) }
    LaunchedEffect(initialServer) {
        if (initialServer != null) {
            details = initialServer
            onInitialShown()
        }
    }
    var importing by remember { mutableStateOf(false) }
    var exporting by remember { mutableStateOf(false) }
    var deleting by remember { mutableStateOf(false) }
    var clearing by remember { mutableStateOf(false) }
    val total by engine.query(0, category, search) { db.count(category, search) }
    // В памяти всегда только одна страница, даже если в базе сотни тысяч записей.
    val servers by engine.query(emptyList<ServerRecord>(), category, sort, search, page) { db.page(category, search, sort, PAGE, page * PAGE) }
    val pages = maxOf(1, (total + PAGE - 1) / PAGE)
    LaunchedEffect(pages) { if (page >= pages) page = pages - 1 }
    val list = rememberLazyListState()
    LaunchedEffect(category, sort, search, page) { list.scrollToItem(0) }
    // Если пользователь стоит в начале, поднявшиеся наверх серверы должны быть видны:
    // без этого список удерживает прежнюю первую строку и уводит новые выше экрана.
    remember(servers) {
        Snapshot.withoutReadObservation {
            if (list.firstVisibleItemIndex == 0 && list.firstVisibleItemScrollOffset == 0 && !list.isScrollInProgress) list.requestScrollToItem(0)
        }
        servers.size
    }
    fun reset() { page = 0; selected = emptySet() }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        ChipRow { Category.entries.forEach { c -> Chip(c.title, category == c) { category = c; reset() } } }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            BigField(search, { search = it; page = 0 }, "Адрес, имя, страна", Modifier.weight(1f), keyboard = androidx.compose.ui.text.input.KeyboardType.Text)
            SortButton(sort) { sort = it; page = 0 }
            IconButton(onClick = { importing = true }) { Icon(Icons.Rounded.FileDownload, "Импорт серверов") }
            IconButton(onClick = { clearing = true }) { Icon(Icons.Rounded.DeleteSweep, "Очистить базу", tint = MaterialTheme.colorScheme.error) }
        }
        SoftCard(Modifier.weight(1f), padding = 0.dp) {
            Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Text("Найдено $total", Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
                val ids = servers.map { it.id }.toSet()
                val whole = ids.isNotEmpty() && selected.containsAll(ids)
                TextButton(onClick = { selected = if (whole) selected - ids else selected + ids }, enabled = ids.isNotEmpty()) { Text(if (whole) "Снять страницу" else "Выбрать страницу") }
            }
            HorizontalDivider()
            if (servers.isEmpty()) Text(if (total == 0) "Здесь пусто. Запустите сканер или импортируйте список." else "Загрузка…", Modifier.padding(16.dp))
            else LazyColumn(Modifier.fillMaxSize(), state = list) {
                items(servers, key = { it.id }) { s ->
                    ServerRow(s, s.id in selected, { selected = if (s.id in selected) selected - s.id else selected + s.id }) { details = s.id }
                    HorizontalDivider(color = MaterialTheme.colorScheme.surfaceContainerHigh)
                }
            }
        }
        if (selected.isNotEmpty()) SoftCard(padding = 6.dp) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Выбрано ${selected.size}", Modifier.weight(1f).padding(start = 6.dp), style = MaterialTheme.typography.titleSmall)
                IconButton(onClick = { selected = emptySet() }, modifier = Modifier.size(32.dp)) { Icon(Icons.Rounded.Close, "Снять выбор", Modifier.size(20.dp)) }
            }
            Row(Modifier.fillMaxWidth()) {
                val blockedView = category == Category.BLOCKED
                Action(Icons.Rounded.Refresh, "Проверить", Modifier.weight(1f)) {
                    if (engine.recheck(selected.toLongArray())) selected = emptySet() else toast(engine.context, "Сканер уже работает: остановите его или дождитесь конца")
                }
                Action(Icons.Rounded.IosShare, "Экспорт", Modifier.weight(1f)) { exporting = true }
                Action(if (blockedView) Icons.Rounded.Restore else Icons.Rounded.Block, if (blockedView) "Вернуть" else "Блок", Modifier.weight(1f)) {
                    val ids = selected; selected = emptySet()
                    io { ids.mapNotNull(engine::server).forEach { if (blockedView) engine.db.unblock(it) else engine.db.block(it, "Исключён вручную") }; engine.changed(); null }
                }
                Action(Icons.Rounded.Delete, "Удалить", Modifier.weight(1f)) { deleting = true }
            }
        }
        if (pages > 1) Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = { page-- }, enabled = page > 0, modifier = Modifier.size(36.dp)) { Icon(Icons.Rounded.ChevronLeft, "Предыдущая страница") }
            Text("Страница ${page + 1} из $pages", Modifier.weight(1f), textAlign = TextAlign.Center, style = MaterialTheme.typography.labelLarge)
            IconButton(onClick = { page++ }, enabled = page + 1 < pages, modifier = Modifier.size(36.dp)) { Icon(Icons.Rounded.ChevronRight, "Следующая страница") }
        }
    }
    details?.let { id -> ServerDetails(engine, id) { details = null } }
    if (importing) ImportDialog(engine) { importing = false }
    if (clearing) ClearDialog(engine, onDone = { reset() }) { clearing = false }
    if (exporting) ExportDialog(engine, selected) { exporting = false }
    if (deleting) AlertDialog(onDismissRequest = { deleting = false }, title = { Text("Удалить серверы: ${selected.size}?") },
        text = { Text("Записи и история их проверок будут удалены.") },
        confirmButton = { TextButton(onClick = { val ids = selected; selected = emptySet(); deleting = false; io { engine.db.delete(ids); engine.changed(); "Удалено: ${ids.size}" } }) { Text("Удалить") } },
        dismissButton = { TextButton(onClick = { deleting = false }) { Text("Отмена") } })
}

@Composable
private fun ClearDialog(engine: UceEngine, onDone: () -> Unit, close: () -> Unit) {
    val io = rememberIo()
    var all by remember { mutableStateOf(false) }
    fun option(value: Boolean, title: String, note: String): @Composable () -> Unit = {
        Row(Modifier.fillMaxWidth().clickable { all = value }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(all == value, { all = value })
            Column { Text(title); Text(note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant) }
        }
    }
    AlertDialog(onDismissRequest = close, title = { Text("Очистить базу серверов") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                option(false, "Только загруженные из источников", "Свои и избранные останутся")()
                option(true, "Все серверы, включая свои", "Вернуть их можно только повторным импортом")()
                Text("История проверок удалённых серверов сотрётся. Источники и чёрный список сохранятся; следующий «Запуск» загрузит списки заново. Отменить нельзя.", style = MaterialTheme.typography.bodySmall)
            }
        },
        confirmButton = { TextButton(onClick = { val keep = !all; close(); onDone(); io { "Удалено серверов: ${engine.clearBase(keep)}" } }) { Text("Удалить", color = MaterialTheme.colorScheme.error) } },
        dismissButton = { TextButton(onClick = close) { Text("Отмена") } })
}

@Composable
internal fun SortButton(sort: SortOrder, onPick: (SortOrder) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }) { Icon(Icons.Rounded.Sort, "Сортировка") }
        DropdownMenu(open, { open = false }) {
            SortOrder.entries.forEach { o -> DropdownMenuItem(text = { Text((if (o == sort) "✓ " else "") + o.title) }, onClick = { open = false; onPick(o) }) }
        }
    }
}

@Composable
private fun Action(icon: ImageVector, title: String, modifier: Modifier, onClick: () -> Unit) {
    Column(modifier.clickable(onClick = onClick).padding(vertical = 6.dp), horizontalAlignment = Alignment.CenterHorizontally) {
        Icon(icon, null, Modifier.size(22.dp), tint = MaterialTheme.colorScheme.primary)
        Text(title, style = MaterialTheme.typography.labelMedium, maxLines = 1)
    }
}

/** Плотная строка: отметка слева, остальная часть открывает карточку. Для неработающих сразу видна причина. */
@Composable
internal fun ServerRow(s: ServerRecord, checked: Boolean, onCheck: () -> Unit, onOpen: () -> Unit) {
    val t = tones
    Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min), verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.width(48.dp).fillMaxHeight().clickable(onClick = onCheck), contentAlignment = Alignment.Center) { Checkbox(checked, null) }
        Row(Modifier.weight(1f).clickable(onClick = onOpen).padding(top = 7.dp, bottom = 7.dp, end = 10.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text((if (s.favorite) "★ " else "") + s.endpoint, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                val details = if (s.status.working) listOf(flag(s.country), if (s.https == true) "HTTPS" else if (s.https == false && s.engine == Engine.NATIVE) "только HTTP" else "", if (s.anonymity != Anonymity.UNKNOWN) s.anonymity.title else "", "рейтинг ${s.score}")
                    else listOf(s.lastError)
                Text((listOf(s.protocol.wire) + details + (if (s.userProvided) "свой" else "")).filter { it.isNotEmpty() }.joinToString(" · "),
                    style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(8.dp))
            val label = when {
                s.status.working -> "${s.latencyMs} мс"
                s.status == ServerStatus.TEMP_UNAVAILABLE -> "Недоступен"
                s.status == ServerStatus.UNTESTED -> "Новый"
                else -> s.status.title
            }
            val color = when {
                s.status == ServerStatus.VERIFIED -> t.good to t.goodSoft
                s.status.working -> t.warn to t.warnSoft
                s.status == ServerStatus.DEAD || s.status == ServerStatus.BLOCKLISTED -> t.bad to t.badSoft
                s.status == ServerStatus.TEMP_UNAVAILABLE -> t.warn to t.warnSoft
                else -> t.info to t.infoSoft
            }
            Pill(label, color.first, color.second)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ServerDetails(engine: UceEngine, id: Long, close: () -> Unit) {
    val context = LocalContext.current
    val io = rememberIo()
    val connect = rememberConnector(engine)
    val server by engine.query<ServerRecord?>(null, id) { server(id) }
    val history by engine.query(emptyList<CheckEntry>(), id) { db.history(id, 40) }
    val s = server ?: return
    var secretWarning by remember { mutableStateOf(false) }
    var exporting by remember { mutableStateOf(false) }
    var removing by remember { mutableStateOf(false) }
    val sourceNames by engine.query("", id) {
        val ids = db.sourcesOf(id).toSet()
        registry.all().filter { it.id in ids }.joinToString { it.name }
    }
    val last = history.maxByOrNull { it.at }
    AlertDialog(onDismissRequest = close, confirmButton = { TextButton(onClick = close) { Text("Закрыть") } },
        title = { Text(s.name.ifBlank { s.endpoint }, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        text = {
            Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) {
                InfoRow("Адрес", s.endpoint)
                InfoRow("Протокол", "${s.protocol.title} · ${s.engine.title}")
                InfoRow("Ссылка", Fingerprint.mask(s.link), copyable = false)
                InfoRow("Статус", (engine.activity(s.id) ?: s.status).title)
                InfoRow("Последняя проверка", if (s.checkedAt <= 0) "ещё не проверялся" else stamp(s.checkedAt))
                InfoRow("Результат проверки", last?.let { outcomeText(it.outcome) }.orEmpty())
                InfoRow("Последний успех", if (s.successAt <= 0) "" else stamp(s.successAt))
                InfoRow("Причина", s.lastError)
                InfoRow("Задержка", if (s.latencyMs < 0) "" else "${s.latencyMs} мс · ${LatencyClass.of(s.latencyMs).title} · медиана ${s.medianMs}")
                key(s.id) { ServerSpeedPanel(engine, s) }
                InfoRow("Рейтинг", "${s.score} из 100 · успешных ${s.successes} из ${s.checks}")
                InfoRow("HTTPS", when (s.https) { true -> "проходит, сертификат проверен"; false -> "не проходит"; null -> "не проверялся" })
                InfoRow("Анонимность", s.anonymity.title)
                InfoRow("IP сервера", s.host)
                InfoRow("Выходной IP", s.exitIp)
                InfoRow("Страна выхода", flag(s.country))
                InfoRow("Добавлен из", if (sourceNames.isNotEmpty()) sourceNames else if (s.userProvided) "добавлен вами" else "")
                if (history.size > 1) {
                    Text("Задержка по проверкам; красные точки — отказы", style = MaterialTheme.typography.labelSmall)
                    val line = MaterialTheme.colorScheme.primary; val bad = MaterialTheme.colorScheme.error
                    Canvas(Modifier.fillMaxWidth().height(64.dp).padding(vertical = 4.dp)) {
                        val points = history.sortedBy { it.at }
                        val max = maxOf(1L, points.maxOf { it.latencyMs }).toFloat()
                        var previous: Offset? = null
                        points.forEachIndexed { i, p ->
                            val x = size.width * i / (points.size - 1)
                            if (p.outcome == Outcome.SUCCESS && p.latencyMs >= 0) {
                                val point = Offset(x, size.height - size.height * p.latencyMs / max)
                                previous?.let { drawLine(line, it, point, 3f) }; drawCircle(line, 3f, point); previous = point
                            } else { if (p.outcome == Outcome.FAILURE) drawCircle(bad, 4f, Offset(x, size.height - 4f)); previous = null }
                        }
                    }
                }
                // Кнопки переносятся на новые строки: за краем экрана не остаётся ни одной, включая «Удалить».
                FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AssistChip(onClick = { close(); connect(UceMode.PROXY, s.id) }, enabled = !s.blocked, label = { Text("Через прокси") })
                    AssistChip(onClick = { engine.recheck(longArrayOf(s.id)) }, label = { Text("Проверить") })
                }
                FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AssistChip(onClick = { io { engine.db.setFavorite(s, !s.favorite); engine.changed(); null } }, label = { Text(if (s.favorite) "Убрать из избранного" else "В избранное") })
                    AssistChip(onClick = { io { engine.db.setReserve(s.id, !s.reserve); engine.changed(); null } }, label = { Text(if (s.reserve) "Из резерва" else "В резерв") })
                    AssistChip(onClick = { copyText(context, s.endpoint) }, label = { Text("Копировать адрес") })
                    AssistChip(onClick = { if (s.hasSecret) secretWarning = true else copyText(context, s.link) }, label = { Text("Копировать ссылку") })
                    AssistChip(onClick = { exporting = true }, label = { Text("Экспорт") })
                    AssistChip(onClick = { io { if (s.blocked) engine.db.unblock(s) else engine.db.block(s, "Исключён вручную"); engine.changed(); null } },
                        label = { Text(if (s.blocked) "Вернуть" else "Исключить") })
                    AssistChip(onClick = { removing = true }, label = { Text("Удалить", color = MaterialTheme.colorScheme.error) })
                }
            }
        })
    if (exporting) ExportDialog(engine, setOf(s.id)) { exporting = false }
    if (removing) AlertDialog(onDismissRequest = { removing = false }, title = { Text("Удалить сервер?") },
        text = { Text(if (engine.connections.state.value.server?.id == s.id && engine.connectionActive) "Сейчас идёт подключение через этот сервер: сначала отключитесь." else "${s.endpoint}: запись и история проверок будут удалены.") },
        confirmButton = { TextButton(enabled = !(engine.connections.state.value.server?.id == s.id && engine.connectionActive),
            onClick = { removing = false; close(); io { engine.db.delete(listOf(s.id)); engine.changed(); "Сервер удалён" } }) { Text("Удалить") } },
        dismissButton = { TextButton(onClick = { removing = false }) { Text("Отмена") } })
    if (secretWarning) AlertDialog(onDismissRequest = { secretWarning = false }, title = { Text("Ссылка содержит секрет") },
        text = { Text("В буфер обмена попадут ключ или пароль. Их смогут прочитать другие приложения.") },
        confirmButton = { TextButton(onClick = { secretWarning = false; copyText(context, s.link) }) { Text("Копировать") } },
        dismissButton = { TextButton(onClick = { secretWarning = false }) { Text("Отмена") } })
}

private fun outcomeText(o: Outcome) = when (o) {
    Outcome.SUCCESS -> "успех"; Outcome.REACHABLE_ONLY -> "порт отвечает, трафик не подтверждён"
    Outcome.FAILURE -> "отказ"; Outcome.INCONCLUSIVE -> "без вердикта"
}

private fun readLimited(stream: java.io.InputStream): String {
    val out = java.io.ByteArrayOutputStream(); val buffer = ByteArray(16 * 1024)
    while (true) { val n = stream.read(buffer); if (n < 0) break; require(out.size() + n <= LinkParser.MAX_INPUT) { "Файл больше 4 МБ" }; out.write(buffer, 0, n) }
    return out.toString("UTF-8")
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ImportDialog(engine: UceEngine, close: () -> Unit) {
    val context = LocalContext.current
    val io = rememberIo()
    var text by remember { mutableStateOf("") }
    var protocol by remember { mutableStateOf<Protocol?>(Protocol.HTTP) }
    var preview by remember { mutableStateOf("") }
    var status by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var done by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    fun run(content: () -> String) {
        busy = true; status = "Загрузка и разбор…"
        scope.launch {
            status = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
                try {
                    val (found, added) = engine.importText(content(), protocol)
                    if (found == 0) "Ничего не распознано" else { done = true; "Найдено профилей: $found, новых добавлено: $added. Они в списке «Все», статус появится после проверки." }
                } catch (e: IllegalArgumentException) { e.message ?: "Ошибка импорта" } catch (e: Exception) { "Ошибка: ${e.javaClass.simpleName}" }
            }
            busy = false
        }
    }
    val file = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) run { context.contentResolver.openInputStream(uri)?.use(::readLimited) ?: "" }
    }
    var qr by remember { mutableStateOf(false) }
    if (qr) ms.contour.scope.scan.QrScannerDialog(onResult = { value ->
        qr = false; text = (if (text.isBlank()) value else "$text\n$value").take(LinkParser.MAX_INPUT)
    }, onClose = { qr = false })
    LaunchedEffect(text, protocol) {
        preview = when {
            text.isBlank() -> ""
            SubscriptionImport.isSubscription(text) -> "Ссылка на подписку: профили загрузятся при импорте"
            text.length > 300_000 -> "Большой список, разбор при импорте"
            else -> {
                kotlinx.coroutines.delay(250)
                val n = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                    LinkParser.extract(text, protocol).mapNotNull { LinkParser.parse(it, "import", true) }.take(5000).count()
                }
                if (n == 0) "Ничего не распознано" else "Распознано серверов: $n"
            }
        }
    }
    val readyToImport = text.isNotBlank()
    ModalBottomSheet(onDismissRequest = close, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).padding(bottom = 24.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Box(Modifier.size(44.dp).clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.primary), contentAlignment = Alignment.Center) {
                    Icon(Icons.Rounded.Add, null, tint = MaterialTheme.colorScheme.onPrimary)
                }
                Column {
                    Text("Импорт серверов", style = MaterialTheme.typography.titleLarge)
                    Text("Список, ссылки профилей или вся подписка", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                AssistChip(onClick = {
                    val clip = (context.getSystemService(android.content.Context.CLIPBOARD_SERVICE) as android.content.ClipboardManager).primaryClip
                    val value = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString().orEmpty()
                    if (value.isEmpty()) toast(context, "Буфер пуст") else text = value.take(LinkParser.MAX_INPUT)
                }, label = { Text("Из буфера", Modifier.fillMaxWidth(), textAlign = TextAlign.Center, maxLines = 1) }, modifier = Modifier.weight(1f))
                AssistChip(onClick = { file.launch(arrayOf("*/*")) },
                    label = { Text("Из файла", Modifier.fillMaxWidth(), textAlign = TextAlign.Center, maxLines = 1) }, modifier = Modifier.weight(1f))
                AssistChip(onClick = { qr = true },
                    label = { Text("QR-код", Modifier.fillMaxWidth(), textAlign = TextAlign.Center, maxLines = 1) }, modifier = Modifier.weight(1f))
            }
            OutlinedTextField(text, { if (it.length <= LinkParser.MAX_INPUT) text = it }, Modifier.fillMaxWidth().height(170.dp),
                shape = RoundedCornerShape(18.dp), placeholder = { Text("https://подписка, vless://…, ip:port — по одному в строке") })
            if (preview.isNotEmpty()) {
                val bad = preview.startsWith("Ничего")
                Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp))
                    .background(if (bad) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.secondaryContainer)
                    .padding(horizontal = 14.dp, vertical = 10.dp)) {
                    Text(preview, style = MaterialTheme.typography.bodyMedium,
                        color = if (bad) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSecondaryContainer)
                }
            }
            Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Адреса вида ip:port без схемы — это", style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center)
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(Protocol.HTTP to "HTTP", Protocol.SOCKS4 to "SOCKS4", Protocol.SOCKS5 to "SOCKS5").forEach { (p, name) ->
                        FilterChip(protocol == p, { protocol = p }, { Text(name, Modifier.fillMaxWidth(), textAlign = TextAlign.Center, maxLines = 1) }, modifier = Modifier.weight(1f))
                    }
                }
            }
            if (status.isNotEmpty()) {
                val failed = !busy && !done
                Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp))
                    .background(if (failed) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.tertiaryContainer)
                    .padding(horizontal = 14.dp, vertical = 10.dp)) {
                    Text(status, style = MaterialTheme.typography.bodyMedium,
                        color = if (failed) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onTertiaryContainer)
                }
            }
            Button(onClick = { if (done) close() else { val value = text; run { value } } }, enabled = (readyToImport || done) && !busy,
                modifier = Modifier.fillMaxWidth().height(52.dp), shape = RoundedCornerShape(16.dp)) { Text(if (done) "Готово" else "Импортировать") }
            TextButton(onClick = close, modifier = Modifier.fillMaxWidth()) { Text("Отмена") }
        }
    }
}

@Composable
private fun ExportDialog(engine: UceEngine, ids: Set<Long>, close: () -> Unit) {
    val context = LocalContext.current
    val io = rememberIo()
    var format by remember { mutableStateOf(Exporter.Format.LINKS) }
    var secrets by remember { mutableStateOf(false) }
    val content = { Exporter.export(ids.mapNotNull(engine::server), format, secrets) }
    var pending by remember { mutableStateOf("") }
    val saver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        val value = pending
        if (uri != null) io { context.contentResolver.openOutputStream(uri)?.use { it.write(value.toByteArray()) }; "Файл сохранён" }
        close()
    }
    val scope = rememberCoroutineScope()
    fun prepare(then: (String) -> Unit) = scope.launchIo(content) { if (it.isBlank()) toast(context, "Нечего экспортировать: записи с секретами исключены") else then(it) }
    AlertDialog(onDismissRequest = close, title = { Text("Экспорт · ${ids.size}") },
        text = {
            Column {
                Picker("Формат: ${format.title}", Exporter.Format.entries.toList(), { it.title }) { format = it }
                Row(verticalAlignment = Alignment.CenterVertically) { Checkbox(secrets, { secrets = it }); Text("Включить пароли и ключи") }
                if (secrets) Text("Файл будет открытым текстом: любой, кто его получит, сможет пользоваться вашими подключениями.", color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
            }
        },
        confirmButton = {
            Row {
                TextButton(onClick = { prepare { copyText(context, it, "Скопировано"); close() } }) { Text("Копировать") }
                TextButton(onClick = { prepare { pending = it; saver.launch("contour-servers.${format.extension}") } }) { Text("В файл") }
            }
        },
        dismissButton = { TextButton(onClick = close) { Text("Отмена") } })
}

private fun kotlinx.coroutines.CoroutineScope.launchIo(work: () -> String, then: (String) -> Unit) {
    launch {
        val value = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { runCatching(work).getOrDefault("") }
        then(value)
    }
}
