@file:OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)

package ms.contour.scope.data

import ms.contour.scope.design.ContourSheet
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.BigField
import ms.contour.scope.design.ConfirmDialog
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.HeaderMenu
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SegmentedTabs
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.TextDialog
import ms.contour.scope.design.open
import ms.contour.scope.design.scoreColor
import ms.contour.scope.design.shareText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import android.app.Activity
import android.content.Context
import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.horizontalScroll
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import ms.contour.scope.DataStore
import ms.contour.scope.Models
import ms.contour.scope.ProtocolRouter
import ms.contour.scope.net.PortRow
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

internal fun dateText(time: Long): String = if (time <= 0) "" else SimpleDateFormat("d MMM yyyy, HH:mm", Locale("ru")).format(Date(time))

/** Открывает цель проекта или записи истории в нужном разделе приложения. */
internal fun openTarget(context: Context, type: String, target: String) {
    val intent = when (type) {
        "IPTV" -> ms.contour.scope.core.Screens.shell(context).putExtra("tab", "tv")
        "IP" -> ms.contour.scope.core.Screens.tool(context).putExtra("screen", "network").putExtra("tab", 1).putExtra("targets", target)
        else -> ms.contour.scope.core.Screens.shell(context).setAction(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, target)
    }
    if (type != "IP") intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
    context.startActivity(intent)
}

@Composable
internal fun typeLook(type: String): Triple<ImageVector, Color, Color> = when (type) {
    "IP" -> Triple(Icons.Rounded.Lan, tones.net, tones.netSoft)
    "IPTV" -> Triple(Icons.Rounded.LiveTv, tones.tv, tones.tvSoft)
    else -> Triple(Icons.Rounded.Language, tones.site, tones.siteSoft)
}

internal fun typeTitle(type: String) = when (type) { "IP" -> "Сеть"; "IPTV" -> "ТВ"; else -> "Сайт" }

/** Read only actual persisted objects/results, not enabled tools, bundled sources or live task rows. */
internal fun loadDataGroups(context: Context): List<DataGroup> {
    val store = DataStore(context)
    val projects = runCatching { store.projects() }.getOrDefault(emptyList())
    fun projectsOf(type: String) = projects.count { it.type == type }
    val audits = runCatching { store.audits().size }.getOrDefault(0)
    val scans = runCatching { store.scans().size }.getOrDefault(0)
    val tvHistory = runCatching { store.iptvHistory().size }.getOrDefault(0)
    val devices = runCatching { ms.contour.scope.DeviceRegistryStore.count(context) }.getOrDefault(0)
    val routers = runCatching { ms.contour.scope.RouterStore.snapshots(context).size }.getOrDefault(0)
    val exposure = runCatching { ms.contour.scope.ExposureStore.runs(context).size }.getOrDefault(0)
    val speed = runCatching { ms.contour.scope.net.SpeedStore.loadHistory(context).size }.getOrDefault(0)
    val dns = runCatching { ms.contour.scope.smartdns.DnsAvailability.savedCheckCount(context) }.getOrDefault(0)
    val channels = runCatching { ms.contour.scope.tv.TvStore.load(context); ms.contour.scope.tv.TvStore.snapshot().size }.getOrDefault(0)
    val recordings = runCatching { ms.contour.scope.tv.TvRecorder.recordings(context).size }.getOrDefault(0)
    val proxies = runCatching {
        if (!context.getDatabasePath("uce.db").isFile) 0 to 0 else {
            val db = ms.contour.scope.uce.UceEngine.get(context).db
            (db.count(ms.contour.scope.uce.Category.ALL) + db.count(ms.contour.scope.uce.Category.BLOCKED)) to db.count(ms.contour.scope.uce.Category.WORKING)
        }
    }.getOrDefault(0 to 0)
    val routingObjects = runCatching {
        if (!context.getDatabasePath("uce.db").isFile) 0 to 0 else {
            val db = ms.contour.scope.uce.UceEngine.get(context).db
            val cards = ms.contour.scope.uce.AppRoutes.load(db).size
            val sources = db.sourceRows().count { row ->
                runCatching { ms.contour.scope.uce.Source.fromJson(org.json.JSONObject(row)).let { it.fetchedAt > 0 || !it.builtIn } }.getOrDefault(false)
            }
            cards to sources
        }
    }.getOrDefault(0 to 0)
    val profiles = runCatching { ms.contour.scope.XrayProfileStore(context).profiles().count { it.configured } }.getOrDefault(0)
    val dpi = runCatching { ms.contour.scope.dpi.DpiSearch.loadSaved(context).size }.getOrDefault(0)
    val radio = runCatching {
        if (!context.getDatabasePath("radio-surveys.db").isFile) 0
        else ms.contour.scope.radio.SurveyStore.get(context).surveys().count { it.count > 0 }
    }.getOrDefault(0)
    val ip = runCatching {
        if (!context.getDatabasePath("ip_intelligence.db").isFile) 0L to 0L
        else ms.contour.scope.IpDataStore(context).use { val status = it.status(); status.geoRows to status.asnRows }
    }.getOrDefault(0L to 0L)
    val captures = runCatching { savedDataFiles(context, false).size }.getOrDefault(0)
    val reports = runCatching { ms.contour.scope.core.ReportLog.count(context) }.getOrDefault(0)
    fun link(label: String, count: Int, route: String, tab: Int = 0, detail: String = "") = DataLink(label, count.toLong(), route, tab, detail)
    return populatedDataGroups(listOf(
        DataGroup(DataSection.SITES, projectsOf("SEO"), audits),
        DataGroup(DataSection.NETWORK, projectsOf("IP"), scans, links = listOf(
            link("Карточки устройств", devices, "network"), link("Снимки роутеров", routers, "network", 5),
            link("Проверки доступа извне", exposure, "network", 4), link("Замеры скорости", speed, "network", 3))),
        DataGroup(DataSection.TV, projectsOf("IPTV"), tvHistory, links = listOf(
            link("Каналы в плейлистах", channels, "tv"), link("Записи ТВ", recordings, "saved-tv-files"))),
        DataGroup(DataSection.ROUTING, links = listOf(
            link("Серверы в каталоге", proxies.first, "keys", ms.contour.scope.uce.RoutingTab.SERVERS, "Рабочих по последней проверке: ${proxies.second}"),
            link("Сохранённые VPN-профили", profiles, "vpn", 1),
            link("Карточки приложений", routingObjects.first, "keys"),
            link("Загруженные и свои источники", routingObjects.second, "keys", ms.contour.scope.uce.RoutingTab.SOURCES))),
        DataGroup(DataSection.DNS, links = listOf(link("Проверенные провайдеры", dns, "smartdns"))),
        DataGroup(DataSection.DPI, links = listOf(link("Результаты подбора", dpi, "dpi"))),
        DataGroup(DataSection.RADIO, links = listOf(link("Сессии измерений", radio, "radio", 1))),
        DataGroup(DataSection.IP_DATABASE, links = listOf(DataLink("Географические диапазоны", ip.first, "ipdb"), DataLink("Диапазоны ASN", ip.second, "ipdb"))),
        DataGroup(DataSection.CAPTURES, links = listOf(link("Сохранённые дампы", captures, "saved-capture-files"))),
        DataGroup(DataSection.REPORTS, reports = reports)
    ))
}

@Composable
fun DataScreen(startTab: Int = 0, openRoute: ((String, Int) -> Unit)? = null) =
    DataLibrary(startTab, openRoute)

@Composable
internal fun DataLibrary(startTab: Int = 0, openRoute: ((String, Int) -> Unit)? = null,
                         loader: (Context) -> List<DataGroup> = ::loadDataGroups) {
    val context = LocalContext.current
    val tasks by ms.contour.scope.core.TaskCenter.tasks.collectAsState()
    // Refresh on actual operation transitions, not every progress tick.
    val taskStates = tasks.map { it.id to it.state }
    var revision by remember { mutableIntStateOf(0) }
    var groups by remember { mutableStateOf<List<DataGroup>?>(null) }
    var selectedName by rememberSaveable(startTab) { mutableStateOf<String?>(null) }
    var viewName by rememberSaveable(startTab) { mutableStateOf<String?>(null) }
    var creating by rememberSaveable { mutableStateOf(false) }
    var storageOpen by remember { mutableStateOf(false) }
    var fileGroup by remember { mutableStateOf<Boolean?>(null) }
    LaunchedEffect(revision, taskStates) {
        groups = withContext(Dispatchers.IO) { populatedDataGroups(loader(context.applicationContext)) }
    }
    val current = groups
    val selected = preferredDataGroup(current.orEmpty(), DataSection.entries.firstOrNull { it.name == selectedName }, startTab)
    val view = selected?.let { preferredDataView(it, DataView.entries.firstOrNull { v -> v.name == viewName }, startTab) }
    val canExportNetwork = current.orEmpty().any { it.section == DataSection.NETWORK && it.storedLinks.any { link -> link.tab in setOf(0, 4, 5) } }
    fun route(name: String, tab: Int) {
        if (name == "saved-tv-files" || name == "saved-capture-files") fileGroup = name == "saved-tv-files"
        else if (openRoute != null) openRoute(name, tab)
        else if (name == "tv") openTarget(context, "IPTV", "")
        else context.startActivity(ms.contour.scope.core.Screens.tool(context).putExtra("screen", name).putExtra("tab", tab))
    }
    fun closeBuilder() { creating = false; revision++ }
    if (creating) {
        BackHandler { closeBuilder() }
        Column(Modifier.fillMaxSize()) {
            TextButton(onClick = ::closeBuilder) { Icon(Icons.Rounded.ArrowBack, null); Text("Назад к данным") }
            ReportsScreen()
        }
    } else Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 2.dp), verticalAlignment = Alignment.CenterVertically) {
            Text("Сохранённые данные", style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
            IconButton(onClick = { revision++ }) { Icon(Icons.Rounded.Refresh, "Обновить данные") }
            IconButton(onClick = { storageOpen = true }) { Icon(Icons.Rounded.Storage, "Хранилище и очистка") }
        }
        if (current == null) LinearProgressIndicator(Modifier.fillMaxWidth())
        else if (selected == null) {
            Box(Modifier.weight(1f).fillMaxWidth().padding(16.dp), contentAlignment = Alignment.Center) {
                EmptyState(Icons.Rounded.Folder, "Сохранённых данных пока нет",
                    "Разделы появятся автоматически после сохранения результата проверки, записи или импорта. Пустые вкладки скрыты.")
            }
        } else {
            if (current.size > 1) Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                current.forEach { group ->
                    FilterChip(selected = selected.section == group.section, onClick = { selectedName = group.section.name; viewName = null },
                        label = { Text(group.section.title) })
                }
            } else Text(selected.section.title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(horizontal = 14.dp, vertical = 6.dp))
            if (selected.views.size > 1) SegmentedTabs(selected.views.map { it.title }, selected.views.indexOf(view ?: selected.views.first()),
                { viewName = selected.views[it].name }, modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp))
            val changed: () -> Unit = { revision++ }
            key(selected.section, view) {
                Box(Modifier.weight(1f).fillMaxWidth()) {
                    when (view) {
                        DataView.PROJECTS -> ProjectsTab(selected.section.type, changed)
                        DataView.RESULTS -> HistoryTab(selected.section.type, changed)
                        DataView.REPORTS -> SavedReports(onNew = { creating = true }, allowNew = canExportNetwork, onChanged = changed)
                        DataView.COLLECTIONS -> LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            items(selected.storedLinks, key = { it.label }) { item ->
                                SoftCard(onClick = { route(item.route, item.tab) }) {
                                    Row(verticalAlignment = Alignment.CenterVertically) {
                                        IconBadge(Icons.Rounded.FolderOpen, tones.info, tones.infoSoft, 40.dp)
                                        Spacer(Modifier.width(10.dp))
                                        Column(Modifier.weight(1f)) {
                                            Text(item.label, style = MaterialTheme.typography.titleSmall)
                                            Text(item.detail.ifBlank { "Открыть сохранённое в разделе" }, style = MaterialTheme.typography.bodySmall)
                                        }
                                        Text(item.count.toString(), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
                                        Icon(Icons.Rounded.ChevronRight, null)
                                    }
                                }
                            }
                            if (selected.section == DataSection.NETWORK && canExportNetwork) item {
                                OutlinedButton(onClick = { creating = true }, modifier = Modifier.fillMaxWidth()) { Text("Сформировать сетевой отчёт") }
                            }
                        }
                        null -> Unit
                    }
                }
            }
        }
    }
    if (storageOpen) StoragePanel(onDismiss = { storageOpen = false; revision++ })
    fileGroup?.let { tv -> SavedDataFiles(tv, { fileGroup = null; revision++ }, { fileGroup = null; route("https-content", 0) }) }
}

// ------------------------------------------------------------------ Проекты

@Composable
internal fun ProjectsTab(fixedType: String? = null, onChanged: () -> Unit = {}) {
    val context = LocalContext.current
    val store = remember { DataStore(context.applicationContext) }
    var version by remember { mutableIntStateOf(0) }
    var projects by remember { mutableStateOf<List<Models.Project>>(emptyList()) }
    var loaded by remember { mutableStateOf(false) }
    var filter by remember { mutableStateOf("ALL") }
    var query by remember { mutableStateOf("") }
    var editing by remember { mutableStateOf<Models.Project?>(null) }
    var adding by remember { mutableStateOf(false) }
    LaunchedEffect(version) {
        projects = withContext(Dispatchers.IO) { try { store.projects().filter { fixedType == null || it.type == fixedType } } catch (e: Exception) { emptyList() } }
        loaded = true
    }
    val modes = buildList {
        if (projects.any { !it.archived }) add("ALL" to "Активные")
        if (projects.any { it.archived }) add("ARCHIVED" to "Архив")
    }
    val effectiveFilter = filter.takeIf { f -> modes.any { it.first == f } } ?: modes.firstOrNull()?.first ?: "ALL"
    val shown = projects.filter { p ->
        (if (effectiveFilter == "ARCHIVED") p.archived else !p.archived) &&
            (query.isBlank() || (p.name + " " + p.target + " " + p.tags + " " + p.notes).contains(query.trim(), true))
    }.sortedWith(compareByDescending<Models.Project> { it.pinned }.thenByDescending { it.updatedAt })

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (modes.size > 1) item {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                modes.forEach { (id, title) -> FilterChip(selected = effectiveFilter == id, onClick = { filter = id }, label = { Text(title) }) }
            }
        }
        if (projects.size > 6) item { BigField(query, { query = it }, "Поиск по названию, адресу или метке", keyboard = KeyboardType.Text) }
        if (loaded && shown.isEmpty() && query.isNotBlank()) item {
            EmptyState(Icons.Rounded.Search, "Ничего не найдено", "Измените запрос поиска.")
        }
        items(shown) { p ->
            val (icon, color, soft) = typeLook(p.type)
            SoftCard(padding = 14.dp, onClick = { openTarget(context, p.type, p.target) }) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    IconBadge(icon, color, soft, 46.dp)
                    Spacer(Modifier.width(12.dp))
                    Column(Modifier.weight(1f)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            if (p.pinned) { Icon(Icons.Rounded.PushPin, null, Modifier.size(14.dp), tint = MaterialTheme.colorScheme.primary); Spacer(Modifier.width(4.dp)) }
                            Text(p.name.ifEmpty { p.target }, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        Text(if (p.type == "IPTV") p.summary else p.target, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(typeTitle(p.type) + " · " + dateText(p.updatedAt), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
                    }
                    if (p.score >= 0) Pill(p.score.toString(), scoreColor(p.score), scoreColor(p.score).copy(alpha = 0.15f))
                    IconButton(onClick = { editing = p }) { Icon(Icons.Rounded.MoreVert, "Ещё") }
                }
                if (p.notes.isNotEmpty()) Text(p.notes, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis, modifier = Modifier.padding(top = 6.dp))
            }
        }
        if (loaded && shown.isNotEmpty() && effectiveFilter != "ARCHIVED" && fixedType == "SEO") item {
            TextButton(onClick = { adding = true }) { Icon(Icons.Rounded.Add, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Добавить сайт") }
        }
    }

    if (adding) TextDialog("Новый сайт", "", "example.ru", onClose = { adding = false }) { value ->
        val target = value.trim()
        if (target.isNotEmpty()) {
            val url = if (target.startsWith("http", true)) target else "https://$target"
            try { store.upsertProject("SEO", target.removePrefix("https://").removePrefix("http://").trimEnd('/'), url, -1, "Проверка ещё не запускалась") } catch (e: Exception) { }
            version++; onChanged()
        }
        adding = false
    }
    editing?.let { p ->
        var name by remember(p) { mutableStateOf(p.name) }
        var notes by remember(p) { mutableStateOf(p.notes) }
        var tags by remember(p) { mutableStateOf(p.tags) }
        fun save(pinned: Boolean = p.pinned, archived: Boolean = p.archived) {
            try { store.updateProjectMetadata(p.type, p.target, name.trim(), notes.trim(), tags.trim(), pinned, archived) } catch (e: Exception) { }
            version++; editing = null; onChanged()
        }
        ContourSheet(onDismissRequest = { editing = null }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 28.dp).verticalScroll(rememberScrollState())) {
                Text(p.target, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Spacer(Modifier.height(10.dp))
                BigField(name, { name = it }, "Название", leading = Icons.Rounded.Label, keyboard = KeyboardType.Text)
                Spacer(Modifier.height(8.dp))
                BigField(notes, { notes = it }, "Заметка", leading = Icons.Rounded.Notes, keyboard = KeyboardType.Text)
                Spacer(Modifier.height(8.dp))
                BigField(tags, { tags = it }, "Метки через запятую", leading = Icons.Rounded.Sell, keyboard = KeyboardType.Text)
                Button(onClick = { save() }, modifier = Modifier.fillMaxWidth().padding(top = 12.dp)) { Text("Сохранить") }
                Row(Modifier.fillMaxWidth().padding(top = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = { save(pinned = !p.pinned) }, modifier = Modifier.weight(1f)) { Text(if (p.pinned) "Открепить" else "Закрепить") }
                    OutlinedButton(onClick = { save(archived = !p.archived) }, modifier = Modifier.weight(1f)) { Text(if (p.archived) "Вернуть" else "В архив") }
                }
                TextButton(onClick = { try { store.removeProject(p.type, p.target) } catch (e: Exception) { }; version++; editing = null; onChanged() },
                    modifier = Modifier.fillMaxWidth(), colors = ButtonDefaults.textButtonColors(contentColor = tones.bad)) { Text("Удалить проект") }
            }
        }
    }
}

// ------------------------------------------------------------------ История

private class HistoryRow(val type: String, val time: Long, val audit: Models.AuditResult? = null, val scan: Models.ScanSession? = null, val tv: Models.IptvSnapshot? = null)

@Composable
internal fun HistoryTab(fixedType: String? = null, onChanged: () -> Unit = {}) {
    val context = LocalContext.current
    val activity = context as? Activity
    val store = remember { DataStore(context.applicationContext) }
    var version by remember { mutableIntStateOf(0) }
    var rows by remember { mutableStateOf<List<HistoryRow>>(emptyList()) }
    val filter = fixedType ?: "ALL"
    var openAudit by remember { mutableStateOf<Models.AuditResult?>(null) }
    var openTv by remember { mutableStateOf<Models.IptvSnapshot?>(null) }
    var openScan by remember { mutableStateOf<Models.ScanSession?>(null) }
    var confirmClear by remember { mutableStateOf(false) }
    val t = tones
    LaunchedEffect(version) {
        rows = withContext(Dispatchers.IO) {
            val list = ArrayList<HistoryRow>()
            if (filter == "ALL" || filter == "SEO") try { store.audits().forEach { list.add(HistoryRow("SEO", it.timestamp, audit = it)) } } catch (e: Exception) { }
            if (filter == "ALL" || filter == "IP") try { store.scans().forEach { list.add(HistoryRow("IP", it.timestamp, scan = it)) } } catch (e: Exception) { }
            if (filter == "ALL" || filter == "IPTV") try { store.iptvHistory().forEach { list.add(HistoryRow("IPTV", it.timestamp, tv = it)) } } catch (e: Exception) { }
            list.sortedByDescending { it.time }
        }
    }
    val shown = rows.filter { filter == "ALL" || it.type == filter }

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        items(shown) { row ->
            val (icon, color, soft) = typeLook(row.type)
            val a = row.audit; val s = row.scan; val tv = row.tv
            SoftCard(padding = 14.dp, onClick = {
                when {
                    a != null -> openAudit = a
                    s != null -> openScan = s
                    else -> openTv = tv
                }
            }) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    IconBadge(icon, color, soft, 42.dp)
                    Spacer(Modifier.width(12.dp))
                    Column(Modifier.weight(1f)) {
                        val title = when {
                            a != null -> a.host.ifEmpty { a.target }
                            s != null -> s.targetExpression
                            else -> "Проверка каналов"
                        }
                        val sub = when {
                            a != null -> if (a.fullCrawl) "Весь сайт · страниц: ${a.pagesCrawled}" else if (a.error.isNotEmpty()) "Сайт не открылся" else "Одна страница"
                            s != null -> "Открытых сервисов: ${s.openResults.size}" + (if (s.cancelled) " · остановлено" else "")
                            tv != null -> "Работает ${tv.playableCount} из ${tv.channelCount}"
                            else -> ""
                        }
                        Text(title, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(sub, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(dateText(row.time), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
                    }
                    if (a != null && a.error.isEmpty()) Pill(a.score.toString(), scoreColor(a.score), scoreColor(a.score).copy(alpha = 0.15f))
                }
            }
        }
        if (shown.isNotEmpty()) item {
            TextButton(onClick = { confirmClear = true }, colors = ButtonDefaults.textButtonColors(contentColor = t.bad)) { Text(if (filter == "ALL") "Очистить всю историю" else "Очистить этот раздел") }
        }
    }

    openAudit?.let { result ->
        ContourSheet(onDismissRequest = { openAudit = null }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 24.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(result.host.ifBlank { result.target }, style = MaterialTheme.typography.titleLarge)
                Text(dateText(result.timestamp) + " · Сохранённый результат", style = MaterialTheme.typography.bodySmall)
                if (result.error.isNotBlank()) Text(result.error, color = tones.bad)
                else {
                    Text("Оценка: ${result.score}/100 · HTTP ${result.httpCode}")
                    Text("Страниц: ${result.pagesCrawled} · Замечаний: ${result.issues.size}")
                    result.issues.take(100).forEach { issue ->
                        SoftCard { Text(issue.title, style = MaterialTheme.typography.titleSmall); Text(issue.evidence, style = MaterialTheme.typography.bodySmall) }
                    }
                }
                OutlinedButton(onClick = { openAudit = null; openTarget(context, "SEO", result.target) }) { Text("Проверить снова") }
            }
        }
    }
    openTv?.let { result ->
        ContourSheet(onDismissRequest = { openTv = null }) {
            Column(Modifier.fillMaxWidth().padding(20.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Сохранённая проверка ТВ", style = MaterialTheme.typography.titleLarge)
                Text(dateText(result.timestamp))
                Text("Доступно: ${result.playableCount} из ${result.channelCount}")
                if (result.source.isNotBlank()) Text(result.source)
                OutlinedButton(onClick = { openTv = null; openTarget(context, "IPTV", "") }) { Text("Открыть ТВ") }
            }
        }
    }

    openScan?.let { s ->
        ContourSheet(onDismissRequest = { openScan = null }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 28.dp).verticalScroll(rememberScrollState())) {
                Text(s.targetExpression, style = MaterialTheme.typography.titleLarge, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Text(dateText(s.timestamp) + " · проверок: ${s.completedProbes} · ${s.durationMs / 1000} с", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.height(8.dp))
                if (s.openResults.isEmpty()) Text("Открытых сервисов не найдено.", style = MaterialTheme.typography.bodyMedium)
                s.openResults.take(300).forEach { r ->
                    Text(r.ip.ifEmpty { r.host }, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, modifier = Modifier.padding(top = 4.dp))
                    PortRow(r) { if (activity != null) try { ProtocolRouter.open(activity, r) } catch (e: Exception) { toast(context, "Не удалось открыть") } }
                }
                Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(onClick = { openScan = null; openTarget(context, "IP", s.targetExpression) }, modifier = Modifier.weight(1f)) { Text("Проверить снова") }
                    OutlinedButton(onClick = { shareText(context, s.openResults.joinToString("\n") { r -> r.ip.ifEmpty { r.host } + ":" + r.port + "  " + r.service }, s.targetExpression) }) { Text("Поделиться") }
                }
            }
        }
    }
    if (confirmClear) ConfirmDialog("Очистить историю?", "Записи будут удалены без возможности восстановления. Проекты останутся.", "Очистить", { confirmClear = false }) {
        try {
            if (filter == "ALL" || filter == "SEO") store.clearHistory()
            if (filter == "ALL" || filter == "IP") store.clearScans()
            if (filter == "ALL" || filter == "IPTV") store.clearIptvHistory()
        } catch (e: Exception) { }
        confirmClear = false; version++; onChanged()
    }
}
