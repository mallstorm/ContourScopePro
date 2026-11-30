package pro.sitescope.app.uce

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.net.VpnService
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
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
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import pro.sitescope.app.ui.SoftCard
import pro.sitescope.app.ui.tones
import pro.sitescope.app.ui.toast
import pro.sitescope.app.vpn.Mitm
import kotlinx.coroutines.delay

/** Каждому приложению свой сервер: карточки внутри одного VPN. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun AppRoutesTab(engine: UceEngine, onServers: () -> Unit) {
    val context = LocalContext.current
    val state by AppRouteService.state.collectAsStateWithLifecycle()
    val scan by engine.scan.collectAsStateWithLifecycle()
    var routes by remember { mutableStateOf(AppRoutes.load(engine.db)) }
    var addApp by remember { mutableStateOf(false) }
    var serverFor by remember { mutableStateOf<Slot?>(null) }
    var serversOf by remember { mutableStateOf<String?>(null) }
    var protect by remember { mutableStateOf(AppRoutes.protect(engine.db)) }
    var recordsOpen by remember { mutableStateOf(false) }
    var sitesOf by remember { mutableStateOf<String?>(null) }
    var menu by remember { mutableStateOf(false) }
    val apps by produceState(emptyList<Pair<String, String>>()) { value = withContext(Dispatchers.IO) { launchableApps(context) } }
    val activeIds = state.health.values.map { it.serverId }.distinct()
    val servers by engine.query(emptyMap<Long, ServerRecord>(), routes, activeIds) {
        (routes.flatMap { it.chain() + it.siteServer } + activeIds).filter { it > 0 }.distinct().mapNotNull { server(it) }.associateBy { it.id }
    }
    fun save(next: List<AppRoute>) { routes = next; AppRoutes.save(engine.db, next) }

    val permission = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (it.resultCode == Activity.RESULT_OK) AppRouteService.start(context) else toast(context, "Разрешение VPN не предоставлено")
    }
    fun launch() {
        // Подключение «одним сервером» выключается: иначе на соседней вкладке остаётся посторонний сервер.
        if (engine.connectionActive) { engine.disconnect(); toast(context, "Подключение с вкладки «Один сервер» выключено") }
        val request = runCatching { VpnService.prepare(context) }.getOrNull()
        if (request != null) permission.launch(request) else AppRouteService.start(context)
    }

    val scope = rememberCoroutineScope()
    val t = tones
    val blockedNow = state.phase == AppRoutesPhase.BLOCKED
    val on = state.phase == AppRoutesPhase.ON || blockedNow
    val ready = routes.any { it.enabled && it.assigned }
    // «Свои адреса» и DNS меняются в разделе VPN: туннель с прежними надо применить заново.
    val signature by produceState("", state.settings) { value = withContext(Dispatchers.IO) { AppRouteEnv.signature(AppRouteEnv.load(context)) } }
    val changed = on && (state.applied != AppRoutes.encode(routes) || state.settings.isNotEmpty() && signature.isNotEmpty() && signature != state.settings)
    val decrypts = routes.any { it.enabled && it.decrypt }
    val certificateMissing by produceState(false, decrypts, recordsOpen) {
        while (decrypts) {
            value = withContext(Dispatchers.IO) { runCatching { Mitm.ensureCa(context); !Mitm.caInstalled(context) }.getOrDefault(false) }
            delay(4000)
        }
        value = false
    }
    val appliedRoutes = remember(state.applied) { AppRoutes.decode(state.applied) }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SoftCard(color = if (on) t.infoSoft else MaterialTheme.colorScheme.surfaceContainerLowest) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Column(Modifier.weight(1f)) {
                    Text("Маршруты приложений · ${state.phase.title}", style = MaterialTheme.typography.titleSmall)
                    Text(when {
                        Build.VERSION.SDK_INT < 29 -> "Нужен Android 10 или новее"
                        state.phase == AppRoutesPhase.ERROR || blockedNow -> state.message
                        changed -> "Изменения ещё не применены"
                        on -> state.message + if (state.unknown > 0) " · не опознано и заблокировано: ${state.unknown}" else ""
                        state.message.isNotEmpty() -> state.message
                        else -> "Каждому приложению свой путь. Приложения без карточки идут как обычно"
                    }, style = MaterialTheme.typography.bodySmall,
                        color = if (state.phase == AppRoutesPhase.ERROR || blockedNow) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            if (on && state.directIp.isNotEmpty()) Text("Ваш IP без туннеля: ${state.directIp}. В приложениях из карточек он не должен появляться.",
                style = MaterialTheme.typography.bodySmall)
            if (certificateMissing) Text("Для расшифровки установите сертификат SiteScope: «Записи и TLS». Без него приложения с расшифровкой покажут ошибки.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                TextButton(onClick = { addApp = true }, enabled = routes.size < AppRoutes.MAX) { Text("+ Приложение") }
                TextButton(onClick = { recordsOpen = true }) { Text("Записи и TLS") }
                Spacer(Modifier.weight(1f))
                Box {
                    IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "Ещё") }
                    DropdownMenu(menu, { menu = false }) {
                        DropdownMenuItem(text = { Text("Не выпускать напрямую при сбое") },
                            trailingIcon = { Checkbox(protect, null) },
                            onClick = { protect = !protect; AppRoutes.setProtect(engine.db, protect) })
                        DropdownMenuItem(text = { Text("Скопировать отчёт") }, onClick = {
                            menu = false
                            scope.launch {
                                val report = withContext(Dispatchers.IO) { appRoutesReport(engine, routes) }
                                (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("SiteScope", report))
                                toast(context, "Отчёт скопирован. Вставьте его в чат")
                            }
                        })
                    }
                }
            }
            if (on && state.tapped && (routes.any { it.enabled && it.record } || state.recording.active)) RecordButton(context, state.recording)
            Row(Modifier.padding(top = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (on || state.phase == AppRoutesPhase.STARTING) {
                    OutlinedButton(onClick = { AppRouteService.stop(context) }, modifier = Modifier.weight(1f)) { Text("Выключить") }
                    if (changed || blockedNow) Button(onClick = { if (ready) launch() else AppRouteService.stop(context) }, modifier = Modifier.weight(1f)) { Text("Применить") }
                } else Button(onClick = { launch() }, enabled = ready && Build.VERSION.SDK_INT >= 29, modifier = Modifier.weight(1f)) { Text("Включить") }
            }
        }
        if (routes.isEmpty()) Text("Добавьте приложение и выберите, как ему выходить в сеть.", style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(routes, key = { it.pkg }) { route ->
                // Результаты и счётчики относятся только к набору серверов, с которым запущен туннель.
                val appliedCard = appliedRoutes.firstOrNull { it.pkg == route.pkg && it.enabled }
                val live = on && route.enabled && appliedCard != null && appliedCard.chain() == route.chain()
                val health = if (live) state.health[route.pkg] else null
                val server = servers[health?.serverId ?: route.serverId]
                val spare = health != null && health.serverId != route.serverId
                SoftCard {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(route.label, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Switch(route.enabled, { v -> save(routes.map { if (it.pkg == route.pkg) it.copy(enabled = v) else it }) })
                        IconButton(onClick = { save(routes.filter { it.pkg != route.pkg }) }) { Icon(Icons.Rounded.DeleteOutline, "Удалить карточку", tint = MaterialTheme.colorScheme.error) }
                    }
                    ChipRow {
                        Chip("Через сервер", !route.direct && route.assigned) { if (route.direct || !route.assigned) serverFor = Slot(route.pkg, 0) }
                        Chip("Напрямую", route.direct) { save(routes.map { if (it.pkg == route.pkg) it.copy(serverId = AppRoutes.DIRECT, reserve = emptyList()) else it }) }
                    }
                    if (spare) Text("Сейчас работает запасной сервер", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.tertiary)
                    if (route.direct) Text("Без внешнего сервера: сайты видят ваш IP. Действуют свои адреса и DNS", style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                    else {
                        if (server == null) Text(if (route.serverId > 0) "Сервер удалён из базы" else "Сервер не выбран", style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error)
                        else {
                            Text("${flag(server.country)} ${server.protocol.title} · ${server.endpoint}", style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(serverLine(server), style = MaterialTheme.typography.bodySmall,
                                color = if (server.status.working) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        Text("Запасных: ${route.chain().size.minus(1).coerceAtLeast(0)}" + when {
                            !route.autoReserve -> " · общий резерв выключен"
                            route.anyCountry -> " · общий резерв, любая страна"
                            else -> " · общий резерв той же страны"
                        }, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
                    }
                    if (route.sites.isNotEmpty()) {
                        val checked = if (live) state.siteHealth[route.pkg] else null
                        Text("Сайты (${route.sites.size}) " + when {
                            !route.siteRuleActive -> "— путь для них не выбран, идут как всё приложение"
                            route.siteServer == AppRoutes.DIRECT -> "→ напрямую"
                            else -> "→ " + (servers[route.siteServer]?.let { "${flag(it.country)} ${it.protocol.title} · ${it.endpoint}" } ?: "сервер удалён из базы")
                        } + (checked?.takeIf { it.text.isNotEmpty() && route.siteServer > 0 }?.let { " · ${it.text}" } ?: ""),
                            style = MaterialTheme.typography.bodySmall, color = if (checked?.ok == false) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    if (on && route.enabled && route.assigned && appliedCard != route)
                        Text("Ещё не применено. Нажмите «Применить»", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                    if (live) {
                        health?.let {
                            Text(it.text + if (it.checkedAt > 0) " · ${stamp(it.checkedAt)}" else "", style = MaterialTheme.typography.bodySmall,
                                color = if (it.ok == false) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
                        }
                        val used = state.traffic[route.pkg] ?: AppTraffic()
                        Text("Через туннель: соединений ${used.connections} · получено ${size(used.down)} · отправлено ${size(used.up)}" +
                            if (used.connections == 0) ". Закройте приложение полностью и откройте снова" else "", style = MaterialTheme.typography.labelMedium)
                    }
                    ChipRow {
                        Chip("Запись", route.record) { save(routes.map { if (it.pkg == route.pkg) it.copy(record = !it.record) else it }) }
                        Chip("Расшифровка", route.decrypt) { save(routes.map { if (it.pkg == route.pkg) it.copy(decrypt = !it.decrypt) else it }) }
                        AssistChip(onClick = { sitesOf = route.pkg }, label = { Text("Сайты") })
                        if (route.serverId > 0) AssistChip(onClick = { serversOf = route.pkg }, label = { Text("Серверы") })
                        if (live && !route.direct) AssistChip(onClick = { AppRouteService.checkNow(context) }, label = { Text("Проверить") })
                        else if (!live && server != null && !route.direct) AssistChip(onClick = { if (!engine.recheck(longArrayOf(server.id))) toast(context, "Дождитесь окончания проверки в сканере") },
                            enabled = !scan.running, label = { Text(if (scan.running) "Идёт проверка" else "Проверить") })
                        if (spare) AssistChip(onClick = { launch() }, label = { Text("Вернуть основной") })
                    }
                }
            }
        }
    }

    if (addApp) ModalBottomSheet(onDismissRequest = { addApp = false }) {
        var search by remember { mutableStateOf("") }
        Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 16.dp)) {
            OutlinedTextField(search, { search = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Поиск приложения") })
            val shown = apps.filter { app -> routes.none { it.pkg == app.first } && (search.isBlank() || app.second.contains(search.trim(), true) || app.first.contains(search.trim(), true)) }
            LazyColumn(Modifier.fillMaxWidth().heightIn(max = 420.dp)) {
                items(shown, key = { it.first }) { (pkg, label) ->
                    Column(Modifier.fillMaxWidth().clickable {
                        val added = AppRoute(pkg, label)
                        save(routes + added); addApp = false; serverFor = Slot(added.pkg, 0)
                    }.padding(vertical = 8.dp)) {
                        Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(pkg, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            }
        }
    }

    routes.firstOrNull { it.pkg == serversOf }?.let { card ->
        ModalBottomSheet(onDismissRequest = { serversOf = null }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Серверы «${card.label}»", style = MaterialTheme.typography.titleMedium)
                val chain = card.chain()
                for (index in 0..minOf(chain.size, AppReserve.BACKUPS)) {
                    val s = chain.getOrNull(index)?.let { servers[it] }
                    Row(Modifier.fillMaxWidth().clickable { serversOf = null; serverFor = Slot(card.pkg, index) }.padding(vertical = 4.dp),
                        verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(if (index == 0) "Основной" else "Запасной $index", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                            Text(when {
                                s != null -> "${flag(s.country)} ${s.protocol.title} · ${s.name.ifBlank { s.endpoint }}"
                                index < chain.size -> "Сервер удалён из базы"
                                else -> "+ Добавить"
                            }, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        if (index > 0 && index < chain.size) IconButton(onClick = {
                            save(routes.map { if (it.pkg == card.pkg) it.withChain(chain.filterIndexed { i, _ -> i != index }) else it })
                        }) { Icon(Icons.Rounded.DeleteOutline, "Убрать запасной", tint = MaterialTheme.colorScheme.error) }
                    }
                }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Если свои не отвечают, брать из общего резерва", Modifier.weight(1f), style = MaterialTheme.typography.bodySmall)
                    Switch(card.autoReserve, { v -> save(routes.map { if (it.pkg == card.pkg) it.copy(autoReserve = v) else it }) })
                }
                if (card.autoReserve) Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Разрешить замену из другой страны", Modifier.weight(1f), style = MaterialTheme.typography.bodySmall)
                    Switch(card.anyCountry, { v -> save(routes.map { if (it.pkg == card.pkg) it.copy(anyCountry = v) else it }) })
                }
            }
        }
    }

    if (recordsOpen) RecordsSheet(state, routes, certificateMissing) { recordsOpen = false }

    routes.firstOrNull { it.pkg == sitesOf }?.let { card ->
        SitesSheet(card, servers[card.siteServer], onDismiss = { sitesOf = null },
            onSave = { next -> save(routes.map { if (it.pkg == next.pkg) next else it }) },
            onPick = { next -> save(routes.map { if (it.pkg == next.pkg) next else it }); sitesOf = null; serverFor = Slot(next.pkg, SITE_SLOT) })
    }

    val slot = serverFor
    val target = routes.firstOrNull { it.pkg == slot?.pkg }
    if (slot != null && target != null) {
        ModalBottomSheet(onDismissRequest = { serverFor = null }) {
            var search by remember { mutableStateOf("") }
            var onlyWorking by remember { mutableStateOf(true) }
            var fastest by remember { mutableStateOf(true) }
            val found by engine.query(emptyList<ServerRecord>(), search, onlyWorking, fastest) {
                db.page(if (onlyWorking) Category.WORKING else Category.ALL, search, if (fastest) SortOrder.LATENCY else SortOrder.SCORE, 150).filter { AppRoutes.supported(it.protocol) }
            }
            Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(if (slot.index == SITE_SLOT) "Сервер для сайтов «${target.label}»" else "Сервер для «${target.label}»", style = MaterialTheme.typography.titleMedium)
                OutlinedTextField(search, { search = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Страна (US, DE…), адрес или имя") })
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Chip("Рабочие", onlyWorking) { onlyWorking = true }
                    Chip("Все", !onlyWorking) { onlyWorking = false }
                    AssistChip(onClick = { serverFor = null; onServers() }, label = { Text("Добавить свой") })
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Chip("Быстрые сначала", fastest) { fastest = true }
                    Chip("По рейтингу", !fastest) { fastest = false }
                }
                if (found.isEmpty()) Text("Подходящих серверов нет. Проверьте базу в сканере или выберите «Все».", style = MaterialTheme.typography.bodySmall)
                LazyColumn(Modifier.fillMaxWidth().heightIn(max = 380.dp)) {
                    items(found, key = { it.id }) { s ->
                        Column(Modifier.fillMaxWidth().clickable {
                            val changedCard = if (slot.index == SITE_SLOT) target.copy(siteServer = s.id) else {
                                val next = if (target.direct) mutableListOf() else target.chain().toMutableList()
                                if (slot.index < next.size) next[slot.index] = s.id else next += s.id
                                target.withChain(next)
                            }
                            save(routes.map { if (it.pkg == target.pkg) changedCard else it }); serverFor = null
                        }.padding(vertical = 8.dp)) {
                            Text("${flag(s.country)} ${s.protocol.title} · ${s.name.ifBlank { s.endpoint }}", maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(serverLine(s), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                }
            }
        }
    }
}

private const val SITE_SLOT = -1

/** Место сервера в карточке: 0 — основной, дальше запасные; [SITE_SLOT] — сервер сайтов-исключений. */
private data class Slot(val pkg: String, val index: Int)

private fun AppRoute.withChain(ids: List<Long>): AppRoute {
    val unique = ids.distinct()
    return copy(serverId = unique.firstOrNull() ?: 0, reserve = unique.drop(1).take(AppReserve.BACKUPS))
}

/** Отчёт для разбора сбоев. Ссылки профилей, пароли и идентификаторы в него не попадают. */
private fun appRoutesReport(engine: UceEngine, routes: List<AppRoute>): String {
    val state = AppRouteService.state.value
    val cards = routes.joinToString("\n") { r ->
        val s = engine.server(r.serverId)
        "${r.pkg} вкл=${r.enabled} запись=${r.record} расшифровка=${r.decrypt} сайтов=${r.sites.size} " +
            if (r.direct) "напрямую" else if (s == null) "без сервера" else "${s.protocol.wire} ${s.country} ${s.status.name}"
    }
    val core = runCatching {
        val process = ProcessBuilder("logcat", "-d", "-t", "2000", "-v", "time").redirectErrorStream(true).start()
        val lines = process.inputStream.bufferedReader().use { it.readLines() }
        process.destroy()
        lines.filter { it.contains("GoLog") }.takeLast(120).joinToString("\n") { AppRoutes.redact(it).take(260) }
    }.getOrElse { "журнал недоступен: ${it.javaClass.simpleName}" }
    return listOf(
        "SiteScope маршруты по приложениям · Android ${Build.VERSION.SDK_INT} · ${Build.MANUFACTURER} ${Build.MODEL}",
        "Состояние: ${state.phase.name} ${state.message} · не опознано ${state.unknown}",
        cards,
        "Проверки:", state.health.entries.joinToString("\n") { "${it.key}: сервер ${it.value.serverId} ${it.value.text}" },
        "Счётчики:", state.traffic.entries.joinToString("\n") { "${it.key}: ${it.value.connections} соед., ${it.value.down}/${it.value.up} байт" },
        "События:", AppRouteService.journal().takeLast(80).joinToString("\n"),
        "Ядро Xray:", core
    ).joinToString("\n")
}

private fun serverLine(s: ServerRecord) = listOfNotNull(
    s.status.title,
    if (s.latencyMs >= 0) "${s.latencyMs} мс" else null,
    s.country.ifBlank { null },
    if (s.exitIp.isNotBlank()) "выход ${s.exitIp}" else null,
    if (s.checkedAt > 0) "проверен ${stamp(s.checkedAt)}" else null,
    if (s.protocol == Protocol.HTTP || s.protocol == Protocol.HTTPS) "без UDP" else null
).joinToString(" · ")

private fun size(bytes: Long) = when {
    bytes < 1024 -> "$bytes Б"
    bytes < 1_048_576 -> "${bytes / 1024} КБ"
    else -> "%.1f МБ".format(bytes / 1_048_576.0)
}
