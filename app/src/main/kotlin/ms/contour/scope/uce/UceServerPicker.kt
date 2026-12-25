package ms.contour.scope.uce

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.BigField
import ms.contour.scope.design.toast

private const val COUNTRY_PAGE = 40
private val PICK_CATEGORIES = listOf(Category.WORKING, Category.ALL, Category.HTTPS, Category.ELITE, Category.ANONYMOUS,
    Category.SOCKS4, Category.SOCKS5, Category.HTTP, Category.VPN, Category.FAVORITE)

/** Сколько серверов фильтра скрыто от приложений и почему. */
internal data class HiddenServers(val unproven: Int = 0, val unsupported: Int = 0) {
    val total get() = unproven + unsupported
    fun text() = "Скрыто серверов: $total. " + listOfNotNull(
        if (unproven > 0) "без пройденной проверки HTTPS — $unproven" else null,
        if (unsupported > 0) "протокол не работает в карточках — $unsupported" else null).joinToString(", ")
}

/** Всё, что показывает экран выбора. Сам экран базу не читает. */
internal data class PickerModel(
    val title: String, val forSites: Boolean, val category: Category, val sort: SortOrder, val search: String,
    val countries: List<CountryCount>, val openCountry: String?, val openServers: List<ServerRecord>,
    val chosen: List<Long>, val picked: Map<Long, ServerRecord>,
    val rotate: Int, val reserve: Boolean, val anyCountry: Boolean, val checking: Boolean,
    val hidden: HiddenServers = HiddenServers()
)

internal interface PickerEvents {
    fun category(value: Category)
    fun sort(value: SortOrder)
    fun search(value: String)
    fun country(code: String)
    fun more()
    fun toggle(id: Long)
    fun makePrimary(id: Long)
    fun rotate(minutes: Int)
    fun reserve(value: Boolean)
    fun anyCountry(value: Boolean)
    fun check()
    fun addOwn(text: String, fallback: Protocol)
    fun otherImport()
    fun save()
    fun cancel()
}

/**
 * Вкладка «Серверы» в режиме выбора для карточки приложения: отмечается один или несколько серверов,
 * первый отмеченный — основной. Показываются только годные приложениям ([AppRoutes.usable]).
 */
@Composable
internal fun ServerPicker(engine: UceEngine, pkg: String, forSites: Boolean, onClose: () -> Unit) {
    val card = remember { AppRoutes.load(engine.db).firstOrNull { it.id == pkg } }
    if (card == null) { LaunchedEffect(Unit) { onClose() }; return }
    val context = LocalContext.current
    val io = rememberIo()
    val limit = if (forSites) 1 else 1 + AppReserve.BACKUPS
    var chosen by rememberSaveable { mutableStateOf((if (forSites) listOf(card.siteServer) else card.chain()).filter { it > 0 }.toLongArray()) }
    var rotate by rememberSaveable { mutableIntStateOf(card.rotateMinutes) }
    var reserve by rememberSaveable { mutableStateOf(card.autoReserve) }
    var anyCountry by rememberSaveable { mutableStateOf(card.anyCountry) }
    var category by rememberSaveable { mutableStateOf(Category.WORKING) }
    var sort by rememberSaveable { mutableStateOf(SortOrder.LATENCY) }
    var search by rememberSaveable { mutableStateOf("") }
    // null — пользователь ещё не трогал разделы; пустая строка в списке стран — «не определена».
    var opened by rememberSaveable { mutableStateOf<String?>(null) }
    var touched by rememberSaveable { mutableStateOf(false) }
    var shown by rememberSaveable { mutableIntStateOf(COUNTRY_PAGE) }
    var importing by remember { mutableStateOf(false) }
    val scan by engine.scan.collectAsState()

    val countries by engine.query(emptyList<CountryCount>(), category, search, sort) { db.countries(category, search, sort, forApps = true) }
    val hidden by engine.query(HiddenServers(), category, search) { db.hiddenFromApps(category, search) }
    // Единственный раздел раскрыт сразу.
    val openCountry = if (!touched && countries.size == 1) countries.first().code else opened
    val openServers by engine.query(emptyList<ServerRecord>(), category, search, sort, openCountry ?: "-", shown) {
        if (openCountry == null) emptyList() else db.page(category, search, sort, shown, forApps = true, country = openCountry)
    }
    // Отмеченные видны и тогда, когда текущий фильтр их не показывает.
    val picked by engine.query(emptyMap<Long, ServerRecord>(), chosen.toList()) { chosen.toList().mapNotNull { server(it) }.associateBy { it.id } }

    val events = object : PickerEvents {
        override fun category(value: Category) { category = value; shown = COUNTRY_PAGE }
        override fun sort(value: SortOrder) { sort = value; shown = COUNTRY_PAGE }
        override fun search(value: String) { search = value; shown = COUNTRY_PAGE }
        override fun country(code: String) { opened = if (openCountry == code) null else code; touched = true; shown = COUNTRY_PAGE }
        override fun more() { shown += COUNTRY_PAGE }
        override fun toggle(id: Long) {
            chosen = when {
                id in chosen -> chosen.filter { it != id }.toLongArray()
                limit == 1 -> longArrayOf(id)
                chosen.size >= limit -> { toast(context, "Не больше $limit серверов"); chosen }
                else -> chosen + id
            }
        }
        override fun makePrimary(id: Long) { chosen = longArrayOf(id) + chosen.filter { it != id }.toLongArray() }
        override fun rotate(minutes: Int) { rotate = minutes }
        override fun reserve(value: Boolean) { reserve = value }
        override fun anyCountry(value: Boolean) { anyCountry = value }
        override fun check() { if (!engine.recheck(chosen)) toast(context, "Дождитесь окончания проверки в сканере") }
        override fun addOwn(text: String, fallback: Protocol) {
            io {
                val sub = SubscriptionImport.isSubscription(text)
                val report = engine.addOwn(text, fallback)
                val ids = report.ids
                val fit = ids.filter { id -> engine.server(id)?.let { AppRoutes.usable(it) } == true }
                if (sub) {
                    if (ids.isEmpty()) "В подписке нет распознанных профилей" else {
                        category = Category.ALL; search = ""; touched = false; opened = null; shown = COUNTRY_PAGE
                        val started = engine.recheck(ids.take(25).toLongArray())
                        "Подписка: распознано ${report.recognized}, новых ${report.added}, уже в базе ${report.recognized - report.added}. " +
                            if (started) "Проверяются первые ${minOf(ids.size, 25)}; отметьте нужные." else "Дождитесь окончания сканирования, затем проверьте список."
                    }
                } else if (fit.isEmpty()) { if (ids.isEmpty()) "Адрес не распознан. Пример: 203.0.113.5:1080" else "Сервер сохранён, но приложениям не подходит" }
                else {
                    val previous = chosen.toSet()
                    val next = if (limit == 1) fit.take(1) else (chosen.toList() + fit).distinct().take(limit)
                    chosen = next.toLongArray()
                    val started = engine.recheck(fit.take(limit).toLongArray())
                    "Новых в базе: ${report.added}, отмечено новых: ${next.count { it !in previous }}." +
                        if (started) " Идёт проверка." else " Проверка занята."
                }
            }
        }
        override fun otherImport() { importing = true }
        override fun save() {
            val ids = chosen.toList()
            val next = AppRoutes.load(engine.db).map {
                when {
                    it.id != pkg -> it
                    forSites -> it.copy(siteServer = ids.firstOrNull() ?: 0)
                    else -> it.withChain(ids).copy(rotateMinutes = if (ids.size > 1) rotate else 0, autoReserve = reserve, anyCountry = anyCountry)
                }
            }
            AppRoutes.save(engine.db, next)
            onClose()
        }
        override fun cancel() = onClose()
    }
    PickerView(PickerModel(if (forSites) "Сервер для сайтов «${card.title}»" else "Серверы для «${card.title}»", forSites, category, sort, search,
        countries, openCountry, openServers, chosen.toList(), picked, rotate, reserve, anyCountry, scan.running, hidden), events,
        icon = { AppStack(card.apps, 32.dp, 3) })
    if (importing) ImportDialog(engine) { importing = false }
}

@Composable
internal fun PickerView(m: PickerModel, e: PickerEvents, icon: @Composable () -> Unit = {}, startOwnOpen: Boolean = false, startTrayOpen: Boolean = false) {
    var ownOpen by rememberSaveable { mutableStateOf(startOwnOpen) }
    var trayOpen by rememberSaveable { mutableStateOf(startTrayOpen) }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            icon()
            Text(m.title, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        ChipRow { PICK_CATEGORIES.forEach { c -> Chip(c.title, m.category == c) { e.category(c) } } }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            BigField(m.search, e::search, "Адрес, имя, код страны", Modifier.weight(1f), keyboard = androidx.compose.ui.text.input.KeyboardType.Text)
            SortButton(m.sort, e::sort)
        }
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            item(key = "own") { OwnAddress(ownOpen, { ownOpen = !ownOpen }, e::addOwn, e::otherImport) }
            if (m.hidden.total > 0) item(key = "hidden") {
                Text(m.hidden.text(), Modifier.padding(horizontal = 8.dp), style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (m.countries.isEmpty()) item(key = "empty") {
                Text("Подходящих серверов нет. Выберите «Все», проверьте базу в сканере или добавьте свой адрес. Прокси без HTTPS здесь не показываются.",
                    Modifier.padding(8.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            items(m.countries, key = { "c" + it.code }) { country ->
                val open = m.openCountry == country.code
                AccordionSection(open, { e.country(country.code) }, header = {
                    Text(flagEmoji(country.code), style = MaterialTheme.typography.headlineMedium)
                    Column(Modifier.weight(1f)) {
                        Text(countryName(country.code), style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        val marked = m.picked.values.count { it.country == country.code && it.id in m.chosen }
                        Text("Серверов ${country.count}" + (if (country.latency >= 0) " · от ${country.latency} мс" else "") + if (marked > 0) " · отмечено $marked" else "",
                            style = MaterialTheme.typography.bodySmall, maxLines = 1,
                            color = if (marked > 0) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    LatencyBars(country.latency)
                }) {
                    // Список догружается порциями: в стране могут быть тысячи записей.
                    if (open) Column(Modifier.padding(start = 6.dp, end = 6.dp, bottom = 6.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        m.openServers.forEach { s -> PickRow(s, m.chosen.indexOf(s.id) + 1, m.forSites) { e.toggle(s.id) } }
                        if (m.openServers.size < country.count && m.openServers.isNotEmpty())
                            TextButton(onClick = e::more, modifier = Modifier.fillMaxWidth()) { Text("Показать ещё (${country.count - m.openServers.size})") }
                    }
                }
            }
        }
        Tray(m, e, trayOpen) { trayOpen = !trayOpen }
    }
}

@Composable
private fun PickRow(s: ServerRecord, order: Int, single: Boolean, onClick: () -> Unit) {
    val on = order > 0
    val color = if (on) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface
    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(13.dp))
        .background(if (on) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerLow)
        .clickable(onClick = onClick).padding(horizontal = 10.dp, vertical = 7.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        OrderBadge(order, single = single)
        Column(Modifier.weight(1f)) {
            Text((if (s.favorite) "★ " else "") + s.name.ifBlank { s.endpoint }, color = color, style = MaterialTheme.typography.bodyMedium,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(listOfNotNull(s.protocol.wire.uppercase(), s.anonymity.takeIf { it != Anonymity.UNKNOWN }?.title,
                if (s.engine == Engine.NATIVE) if (s.https == true) "HTTPS ✓" else "HTTPS не проверен" else null,
                if (s.userProvided) "свой" else null, if (!s.status.working) s.status.title else null).joinToString(" · "),
                color = color, style = MaterialTheme.typography.labelSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        Column(horizontalAlignment = Alignment.End) {
            LatencyBars(if (s.status.working) s.latencyMs else -1)
            if (s.status.working && s.latencyMs >= 0) Text("${s.latencyMs} мс", color = color, style = MaterialTheme.typography.labelSmall)
        }
    }
}

/** Ввод своего адреса прямо в списке: добавленный сервер сразу получает отметку. */
@Composable
private fun OwnAddress(open: Boolean, onToggle: () -> Unit, onAdd: (String, Protocol) -> Unit, onOther: () -> Unit) {
    val context = LocalContext.current
    var text by rememberSaveable { mutableStateOf("") }
    var fallback by rememberSaveable { mutableStateOf(Protocol.SOCKS5) }
    AccordionSection(open, onToggle, header = {
        Box(Modifier.size(40.dp).clip(RoundedCornerShape(13.dp)).background(MaterialTheme.colorScheme.primary), contentAlignment = Alignment.Center) {
            Icon(Icons.Rounded.Add, null, tint = MaterialTheme.colorScheme.onPrimary)
        }
        Column(Modifier.weight(1f)) {
            Text("Добавить свой адрес", style = MaterialTheme.typography.titleSmall)
            Text("Прокси, ссылка профиля или вся подписка", style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }) {
        Column(Modifier.padding(start = 12.dp, end = 12.dp, bottom = 10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            OutlinedTextField(text, { if (it.length <= LinkParser.MAX_INPUT) text = it }, Modifier.fillMaxWidth(), minLines = 2, maxLines = 4,
                placeholder = { Text("203.0.113.5:1080, vless://… или https://подписка") })
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Адрес без схемы:", style = MaterialTheme.typography.labelMedium)
                Chip("SOCKS5", fallback == Protocol.SOCKS5) { fallback = Protocol.SOCKS5 }
                Chip("HTTP", fallback == Protocol.HTTP) { fallback = Protocol.HTTP }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = {
                    val clip = (context.getSystemService(android.content.Context.CLIPBOARD_SERVICE) as android.content.ClipboardManager).primaryClip
                    val value = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString().orEmpty()
                    if (value.isEmpty()) toast(context, "Буфер пуст") else text = value.take(LinkParser.MAX_INPUT)
                }) { Text("Вставить") }
                Button(onClick = { onAdd(text, fallback); text = "" }, enabled = text.isNotBlank(), modifier = Modifier.weight(1f)) { Text("Добавить и отметить", maxLines = 1) }
            }
            TextButton(onClick = onOther) { Text("Из файла или по QR-коду") }
        }
    }
}

/** Нижняя панель: сколько отмечено, порядок и смена (раскрывается) и главные кнопки. */
@Composable
private fun Tray(m: PickerModel, e: PickerEvents, open: Boolean, onToggle: () -> Unit) {
    val shape = RoundedCornerShape(18.dp)
    Column(Modifier.fillMaxWidth().clip(shape).background(MaterialTheme.colorScheme.surfaceContainerHigh)
        .border(1.dp, MaterialTheme.colorScheme.outlineVariant, shape)) {
        if (!m.forSites) AccordionHeader(open, onToggle) {
            Column(Modifier.weight(1f)) {
                Text(if (m.chosen.isEmpty()) "Отметьте один или несколько серверов" else "Отмечено ${m.chosen.size} из ${1 + AppReserve.BACKUPS}",
                    style = MaterialTheme.typography.titleSmall)
                Text((if (m.chosen.size > 1) rotationText(m.rotate).replaceFirstChar { it.uppercase() } else "Порядок и смена") +
                    if (m.reserve) " · резерв включён" else "", style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        if (!m.forSites) AccordionBody(open) {
            Column(Modifier.heightIn(max = 230.dp).verticalScroll(rememberScrollState()).padding(horizontal = 12.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp)) {
                m.chosen.forEachIndexed { i, id ->
                    val s = m.picked[id]
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OrderBadge(i + 1, 24.dp)
                        Text((s?.let { "${flagEmoji(it.country)} ${it.endpoint}" } ?: "удалён из базы") + if (s != null && !AppRoutes.usable(s)) " · не годится" else "",
                            Modifier.weight(1f), style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis,
                            color = if (s != null && !AppRoutes.usable(s)) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
                        if (i > 0) IconButton(onClick = { e.makePrimary(id) }, modifier = Modifier.size(34.dp)) { Icon(Icons.Rounded.VerticalAlignTop, "Сделать основным", Modifier.size(18.dp)) }
                        IconButton(onClick = { e.toggle(id) }, modifier = Modifier.size(34.dp)) { Icon(Icons.Rounded.Close, "Убрать", Modifier.size(18.dp)) }
                    }
                }
                if (m.chosen.size > 1) {
                    ChipRow { AppRoutes.ROTATE_CHOICES.forEach { minutes ->
                        Chip(if (minutes == 0) "Смена при сбое" else if (minutes < 60) "$minutes мин" else "${minutes / 60} ч", m.rotate == minutes) { e.rotate(minutes) }
                    } }
                    if (m.rotate > 0) Text("При каждой смене соединения всех карточек ненадолго обрываются", style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                ChipRow {
                    Chip("Общий резерв, если все откажут", m.reserve) { e.reserve(!m.reserve) }
                    if (m.reserve) Chip("Любая страна", m.anyCountry) { e.anyCountry(!m.anyCountry) }
                }
            }
        }
        Row(Modifier.padding(start = 10.dp, end = 10.dp, bottom = 8.dp, top = if (m.forSites) 8.dp else 0.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            TextButton(onClick = e::cancel) { Text("Отмена") }
            if (m.chosen.isNotEmpty()) OutlinedButton(onClick = e::check, enabled = !m.checking) { Text(if (m.checking) "Проверка…" else "Проверить", maxLines = 1) }
            Button(onClick = e::save, enabled = m.chosen.isNotEmpty(), modifier = Modifier.weight(1f)) { Text("Применить", maxLines = 1) }
        }
    }
}
