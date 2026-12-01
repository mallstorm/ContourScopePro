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
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.ui.graphics.Color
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
internal fun AppRoutesTab(engine: UceEngine, openCard: String, onOpenCard: (String) -> Unit, onPick: (pkg: String, forSites: Boolean) -> Unit) {
    val context = LocalContext.current
    val state by AppRouteService.state.collectAsStateWithLifecycle()
    val scan by engine.scan.collectAsStateWithLifecycle()
    var routes by remember { mutableStateOf(AppRoutes.load(engine.db)) }
    var addApp by remember { mutableStateOf(false) }
    var protect by remember { mutableStateOf(AppRoutes.protect(engine.db)) }
    var recordsOpen by remember { mutableStateOf(false) }
    var sitesOf by remember { mutableStateOf<String?>(null) }
    var menu by remember { mutableStateOf(false) }
    val apps by produceState(emptyList<LaunchApp>()) { value = withContext(Dispatchers.IO) { AppGroups.load(context) } }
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

    val list = rememberLazyListState()
    LaunchedEffect(openCard) { routes.indexOfFirst { it.pkg == openCard }.takeIf { it >= 0 }?.let { list.animateScrollToItem(it) } }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        RoutesHero(
            title = "Маршруты · ${state.phase.title}",
            message = when {
                Build.VERSION.SDK_INT < 29 -> "Нужен Android 10 или новее"
                state.phase == AppRoutesPhase.ERROR || blockedNow -> state.message
                changed -> "Изменения ещё не применены"
                on -> state.message + if (state.unknown > 0) " · не опознано и заблокировано: ${state.unknown}" else ""
                state.message.isNotEmpty() -> state.message
                else -> "Каждому приложению свой путь. Приложения без карточки идут как обычно"
            },
            running = on || state.phase == AppRoutesPhase.STARTING, healthy = state.phase == AppRoutesPhase.ON,
            alarm = state.phase == AppRoutesPhase.ERROR || blockedNow,
            primary = when {
                on || state.phase == AppRoutesPhase.STARTING -> if (changed || blockedNow) "Применить" else null
                else -> "Включить"
            },
            primaryEnabled = if (on || state.phase == AppRoutesPhase.STARTING) true else ready && Build.VERSION.SDK_INT >= 29,
            onPrimary = { if ((on || state.phase == AppRoutesPhase.STARTING) && !ready) AppRouteService.stop(context) else launch() },
            onStop = { AppRouteService.stop(context) },
            onRecords = { recordsOpen = true },
            menu = {
                Box {
                    IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "Ещё", tint = Color.White) }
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
            })
        if (on && state.directIp.isNotEmpty()) Text("Ваш IP без туннеля: ${state.directIp}. В приложениях из карточек он не должен появляться.",
            style = MaterialTheme.typography.bodySmall)
        if (certificateMissing) Text("Для расшифровки установите сертификат SiteScope: «Записи и TLS». Без него приложения с расшифровкой покажут ошибки.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        if (on && state.tapped && (routes.any { it.enabled && it.record } || state.recording.active)) RecordButton(context, state.recording)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Приложения ${routes.size} из ${AppRoutes.MAX}", Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
            FilledTonalButton(onClick = { addApp = true }, enabled = routes.size < AppRoutes.MAX) {
                Icon(Icons.Rounded.Add, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Добавить")
            }
        }
        if (routes.isEmpty()) Text("Нажмите «Добавить», отметьте приложения и выберите, как им выходить в сеть.", style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), state = list, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(routes, key = { it.pkg }) { route ->
                // Результаты и счётчики относятся только к набору серверов, с которым запущен туннель.
                val appliedCard = appliedRoutes.firstOrNull { it.pkg == route.pkg && it.enabled }
                val live = on && route.enabled && appliedCard != null && appliedCard.chain() == route.chain()
                val health = if (live) state.health[route.pkg] else null
                val server = servers[health?.serverId ?: route.serverId]
                val check: (() -> Unit)? = when {
                    route.direct -> null
                    live -> ({ AppRouteService.checkNow(context) })
                    server != null && !scan.running -> ({ if (!engine.recheck(longArrayOf(server.id))) toast(context, "Дождитесь окончания проверки в сканере") })
                    else -> null
                }
                fun change(transform: (AppRoute) -> AppRoute) = save(routes.map { if (it.pkg == route.pkg) transform(it) else it })
                AppCardView(route, servers,
                    live = if (live) LiveCard(health, state.siteHealth[route.pkg], state.traffic[route.pkg] ?: AppTraffic()) else null,
                    pending = on && route.enabled && route.assigned && appliedCard != route,
                    open = openCard == route.pkg,
                    onToggle = { onOpenCard(if (openCard == route.pkg) "" else route.pkg) },
                    onEnabled = { v -> change { it.copy(enabled = v) } },
                    onDelete = { save(routes.filter { it.pkg != route.pkg }) },
                    onServers = { onPick(route.pkg, false) },
                    onDirect = { change { it.copy(serverId = AppRoutes.DIRECT, reserve = emptyList()) } },
                    onRecord = { change { it.copy(record = !it.record) } },
                    onDecrypt = { change { it.copy(decrypt = !it.decrypt) } },
                    onSites = { sitesOf = route.pkg },
                    checkTitle = if (scan.running && !live) "Проверка…" else "Проверить",
                    onCheck = check,
                    onReturnPrimary = { if (changed) launch() else AppRouteService.returnPrimary(context, route.pkg) })
            }
        }
    }

    if (addApp) ModalBottomSheet(onDismissRequest = { addApp = false }, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        AddAppsPanel(apps.filter { app -> routes.none { it.pkg == app.pkg } }, AppRoutes.MAX - routes.size, { chosen ->
            save(routes + chosen.map { AppRoute(it.pkg, it.label) })
            addApp = false
            val first = chosen.first().pkg
            onOpenCard(first)
            if (chosen.size == 1) onPick(first, false) else toast(context, "Откройте каждую карточку и выберите, как приложению выходить в сеть")
        }, Modifier.fillMaxHeight(0.88f))
    }

    if (recordsOpen) RecordsSheet(state, routes, certificateMissing) { recordsOpen = false }

    routes.firstOrNull { it.pkg == sitesOf }?.let { card ->
        SitesSheet(card, servers[card.siteServer], onDismiss = { sitesOf = null },
            onSave = { next -> save(routes.map { if (it.pkg == next.pkg) next else it }) },
            onPick = { next -> save(routes.map { if (it.pkg == next.pkg) next else it }); sitesOf = null; onPick(next.pkg, true) })
    }

}

internal fun AppRoute.withChain(ids: List<Long>): AppRoute {
    val unique = ids.distinct()
    return copy(serverId = unique.firstOrNull() ?: 0, reserve = unique.drop(1).take(AppReserve.BACKUPS))
}

internal fun rotationText(minutes: Int) = when {
    minutes <= 0 -> "смена только при сбое"
    minutes < 60 -> "смена каждые $minutes мин"
    else -> "смена каждые ${minutes / 60} ч"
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

internal fun serverLine(s: ServerRecord) = listOfNotNull(
    s.status.title,
    when { s.engine != Engine.NATIVE -> null; s.https == true -> "HTTPS ✓"; s.https == false -> "без HTTPS"; else -> "HTTPS не проверен" },
    if (s.latencyMs >= 0) "${s.latencyMs} мс" else null,
    s.country.ifBlank { null },
    if (s.exitIp.isNotBlank()) "выход ${s.exitIp}" else null,
    if (s.checkedAt > 0) "проверен ${stamp(s.checkedAt)}" else null,
    if (s.protocol == Protocol.HTTP || s.protocol == Protocol.HTTPS) "без UDP" else null
).joinToString(" · ")
