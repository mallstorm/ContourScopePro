package ms.contour.scope.uce

import ms.contour.scope.design.ContourSheet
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
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.tones
import ms.contour.scope.design.toast
import ms.contour.scope.vpn.Mitm
import kotlinx.coroutines.delay

/** Каждому приложению свой сервер: карточки внутри одного VPN. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun AppRoutesTab(engine: UceEngine, openCard: String, onOpenCard: (String) -> Unit, onSettings: (Int) -> Unit, onPick: (pkg: String, forSites: Boolean) -> Unit) {
    val context = LocalContext.current
    val state by AppRouteService.state.collectAsStateWithLifecycle()
    val scan by engine.scan.collectAsStateWithLifecycle()
    val dpiRuntime by ms.contour.scope.dpi.DpiRuntime.state.collectAsStateWithLifecycle()
    val dpi = DpiCardStatus(
        rememberedPort = ms.contour.scope.dpi.DpiStore.lastBoundProxyPort(context),
        runtimePort = dpiRuntime.port.takeIf { dpiRuntime.mode == "proxy" && it > 0 },
        phase = dpiRuntime.phase
    )
    val scope = rememberCoroutineScope()
    var pendingWrite by remember(engine.db) { mutableStateOf(AppRouteSaveQueue.pending(engine.db)) }
    var routes by remember(engine.db) { mutableStateOf(pendingWrite?.routes ?: AppRoutes.load(engine.db)) }
    var persisted by remember(engine.db) { mutableStateOf(routes) }
    val externalRevision by AppRouteSaveQueue.externalRevision.collectAsStateWithLifecycle()
    var applying by remember { mutableStateOf(false) }
    var applyJob by remember { mutableStateOf<kotlinx.coroutines.Job?>(null) }
    var saveFailed by remember { mutableStateOf(false) }
    LaunchedEffect(externalRevision) {
        if (externalRevision > 0 && pendingWrite == null) {
            val fresh = withContext(Dispatchers.IO) { AppRoutes.load(engine.db) }
            if (pendingWrite == null && !saveFailed) { routes = fresh; persisted = fresh }
        }
    }
    LaunchedEffect(pendingWrite) {
        val ticket = pendingWrite ?: return@LaunchedEffect
        val result = ticket.result.await()
        if (pendingWrite === ticket) {
            pendingWrite = null
            result.onSuccess { routes = it; persisted = it; saveFailed = false }.onFailure { failure ->
                if (failure is AppRouteSaveQueue.Conflict) {
                    val fresh = withContext(Dispatchers.IO) { AppRoutes.load(engine.db) }
                    if (pendingWrite == null) { routes = fresh; persisted = fresh; saveFailed = false }
                    toast(context, "Маршруты изменились. Повторите действие.")
                } else {
                    saveFailed = true
                    toast(context, "Не удалось сохранить маршруты. Нажмите «Применить» для повтора.")
                }
            }
        }
    }
    var addApp by remember { mutableStateOf(false) }
    /** Карточка, в которую добавляются приложения; null — создаются новые. */
    var addInto by remember { mutableStateOf<String?>(null) }
    var protect by remember { mutableStateOf(AppRoutes.protect(engine.db)) }
    var inheritDnsHosts by remember { mutableStateOf(AppRouteEnv.inherit(engine.db)) }
    var recordsOpen by remember { mutableStateOf(false) }
    var cloudWarpOf by remember { mutableStateOf<String?>(null) }
    var smartDnsOf by remember { mutableStateOf<String?>(null) }
    var sitesOf by remember { mutableStateOf<String?>(null) }
    var adsOf by remember { mutableStateOf<String?>(null) }
    var menu by remember { mutableStateOf(false) }
    var savedProfile by remember { mutableStateOf(false) }
    val availableApps by produceState<List<LaunchApp>?>(null) { value = withContext(Dispatchers.IO) { AppGroups.load(context) } }
    val apps = availableApps.orEmpty()
    val activeIds = state.health.values.map { it.serverId }.distinct()
    val servers by engine.query(emptyMap<Long, ServerRecord>(), routes, activeIds) {
        (routes.flatMap { it.chain() + it.siteServer } + activeIds).filter { it > 0 }.distinct().mapNotNull { server(it) }.associateBy { it.id }
    }
    fun save(next: List<AppRoute>) {
        // Publish the draft immediately; SQLite normalization/write and journal retirement are serialized off the UI.
        val expected = if (pendingWrite != null) routes else persisted
        routes = next
        saveFailed = false
        pendingWrite = AppRouteSaveQueue.submit(engine.db, next, expected)
    }

    suspend fun awaitSaved(expected: List<AppRoute>): Boolean {
        if (saveFailed) save(expected)
        val ticket = pendingWrite
        if (ticket != null && ticket.result.await().isFailure) return false
        if (routes != expected) {
            toast(context, "Настройки изменились. Повторите действие.")
            return false
        }
        return true
    }

    fun pickLocalDpi(card: AppRoute, port: Int) {
        scope.launch {
            val result = withContext(Dispatchers.IO) { runCatching {
                check(ms.contour.scope.dpi.DpiRuntime.ownedBy("service") &&
                    ms.contour.scope.dpi.DpiRuntime.port == port) { "Локальный DPI больше не работает на выбранном порту" }
                val id = engine.addOwn("socks5://127.0.0.1:$port#Local-DPI", Protocol.SOCKS5).ids.single()
                val server = requireNotNull(engine.server(id))
                check(!server.blocked) { "Локальный прокси находится в чёрном списке" }
                id
            } }
            if (routes.firstOrNull { it.id == card.id } != card) return@launch
            result.onSuccess { id ->
                save(routes.map { if (it.id == card.id) it.withLocalDpi(id) else it })
                toast(context, "Локальный DPI выбран. Нажмите «Применить» вверху")
            }.onFailure { toast(context, it.message ?: "Не удалось выбрать локальный DPI") }
        }
    }

    fun pickSaved(id: String, sites: Boolean) {
        val expected = routes
        scope.launch { if (awaitSaved(expected)) onPick(id, sites) }
    }

    fun startRoutes() {
        try { ms.contour.scope.vpn.session.VpnSessionManager.startAppRoutes(context) }
        catch (e: Exception) { toast(context, e.message ?: "VPN не запущен") }
    }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (it.resultCode == Activity.RESULT_OK) startRoutes() else { ms.contour.scope.vpn.session.VpnSessionManager.consentDenied(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES); toast(context, "Разрешение VPN не предоставлено") }
    }
    fun launch() {
        if (applying || state.applying) return
        val expected = routes
        applying = true
        applyJob = scope.launch applyRequest@{
            try {
                if (!awaitSaved(expected)) return@applyRequest
                val conflict = withContext(Dispatchers.Default) { AppSmartDns.conflict(expected) }
                if (routes != expected) { toast(context, "Настройки изменились. Нажмите «Применить» снова."); return@applyRequest }
                if (conflict != null) { toast(context, conflict); return@applyRequest }
                if (engine.connectionActive) { toast(context, "Сначала выключите локальный прокси и дождитесь остановки"); return@applyRequest }
                val request = runCatching { ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(context, ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES) }.getOrNull()
                if (request != null) permission.launch(request) else startRoutes()
            } finally { applying = false }
        }
    }
    val blockedNow = state.phase == AppRoutesPhase.BLOCKED
    val on = state.phase == AppRoutesPhase.ON || blockedNow
    val smartConflict = remember(routes) { AppSmartDns.conflict(routes) }
    val ready = routes.any { it.enabled && it.assigned }
    // «Свои адреса» и DNS меняются в разделе VPN: туннель с прежними надо применить заново.
    val signature by produceState("", state.settings, inheritDnsHosts) {
        value = withContext(Dispatchers.IO) { AppRouteEnv.signature(AppRouteEnv.load(context, engine.db)) }
    }
    val encoded by produceState<Pair<List<AppRoute>, String>?>(null, routes) {
        val snapshot = routes
        value = snapshot to withContext(Dispatchers.Default) { AppRoutes.encode(snapshot) }
    }
    // A missing async fingerprint is not a settings change; do not briefly offer a redundant Apply on return.
    val changed = on && AppRoutePresentation.hasChanges(encoded?.takeIf { it.first == routes }?.second, state.applied, state.settings, signature)
    val decrypts = routes.any { it.enabled && it.decrypt }
    val certificateMissing by produceState(false, decrypts, recordsOpen) {
        while (decrypts) {
            value = withContext(Dispatchers.IO) { runCatching { Mitm.ensureCa(context); !Mitm.caInstalled(context) }.getOrDefault(false) }
            delay(4000)
        }
        value = false
    }
    val appliedSnapshot by produceState<Pair<String, List<AppRoute>>?>(null, state.applied) {
        val encoded = state.applied
        value = encoded to withContext(Dispatchers.Default) { AppRoutes.decode(encoded) }
    }
    val appliedKnown = on && state.applied.isNotBlank() && appliedSnapshot?.first == state.applied
    val appliedRoutes = appliedSnapshot?.takeIf { it.first == state.applied }?.second.orEmpty()

    val list = rememberLazyListState()
    LaunchedEffect(openCard) { routes.indexOfFirst { it.id == openCard }.takeIf { it >= 0 }?.let { list.animateScrollToItem(it) } }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        RoutesHero(
            title = "Маршруты · ${state.phase.title}",
            message = when {
                Build.VERSION.SDK_INT < 29 -> "Нужен Android 10 или новее"
                state.phase == AppRoutesPhase.ERROR || blockedNow -> state.message
                smartConflict != null -> smartConflict
                applying -> "Сохраняю и подготавливаю настройки…"
                state.applying -> state.applyStage.ifBlank { "Применяю настройки…" }
                pendingWrite != null -> "Сохраняю настройки…"
                saveFailed -> "Не удалось сохранить настройки"
                changed -> "Изменения ещё не применены"
                on -> state.message + if (state.unknown > 0) " · не опознано и заблокировано: ${state.unknown}" else ""
                state.message.isNotEmpty() -> state.message
                else -> "Каждому приложению свой путь. Приложения без карточки идут как обычно"
            },
            running = on || state.phase == AppRoutesPhase.STARTING, healthy = state.phase == AppRoutesPhase.ON,
            alarm = state.phase == AppRoutesPhase.ERROR || blockedNow,
            primary = when {
                applying || state.applying -> "Применяю…"
                on || state.phase == AppRoutesPhase.STARTING -> if (changed || blockedNow || saveFailed) "Применить" else null
                else -> "Включить"
            },
            primaryEnabled = !applying && !state.applying && (if (on || state.phase == AppRoutesPhase.STARTING) true else ready && Build.VERSION.SDK_INT >= 29),
            onPrimary = { if ((on || state.phase == AppRoutesPhase.STARTING) && !ready) ms.contour.scope.vpn.session.VpnSessionManager.stopAppRoutes(context) else launch() },
            onStop = { applyJob?.cancel(); applying = false; ms.contour.scope.vpn.session.VpnSessionManager.stopAppRoutes(context) },
            onRecords = { recordsOpen = true },
            menu = {
                Box {
                    IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "Ещё", tint = Color.White) }
                    DropdownMenu(menu, { menu = false }) {
                        DropdownMenuItem(text = { Text("Не выпускать напрямую при сбое") },
                            trailingIcon = { Checkbox(protect, null) },
                            onClick = { protect = !protect; AppRoutes.setProtect(engine.db, protect) })
                        DropdownMenuItem(text = { Text("Применять общие DNS и Hosts к карточкам") },
                            trailingIcon = { Checkbox(inheritDnsHosts, null) },
                            onClick = {
                                inheritDnsHosts = !inheritDnsHosts
                                AppRouteEnv.setInherit(engine.db, inheritDnsHosts)
                                menu = false
                                if (on) toast(context, "Настройка вступит в силу после «Применить»")
                            })
                        DropdownMenuItem(text = { Text("Свои адреса · Hosts") }, onClick = { menu = false; onSettings(0) })
                        DropdownMenuItem(text = { Text("DNS-серверы") }, onClick = { menu = false; onSettings(2) })
                        DropdownMenuItem(text = { Text("Журнал маршрутизации") }, onClick = { menu = false; onSettings(5) })
                        DropdownMenuItem(text = { Text("Копировать настройки общего профиля") }, onClick = { menu = false; savedProfile = true })
                        DropdownMenuItem(text = { Text("Скопировать отчёт") }, onClick = {
                            menu = false
                            scope.launch {
                                val report = withContext(Dispatchers.IO) { appRoutesReport(engine, routes) }
                                (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("ContourScope", report))
                                toast(context, "Отчёт скопирован. Вставьте его в чат")
                            }
                        })
                    }
                }
            })
        if (dpiRuntime.phase == ms.contour.scope.dpi.DpiPhase.RUNNING && dpiRuntime.mode == "proxy") {
            Text("Локальный DPI · " + ms.contour.scope.dpi.gatewayBriefFor(dpiRuntime),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        CloudWarpPanel(engine, routes, state)
        if (on && state.directIp.isNotEmpty()) Text("IP без сервера: ${state.directIp}. На карточках «Напрямую» этот адрес ожидаем.",
            style = MaterialTheme.typography.bodySmall)
        if (certificateMissing) Text("Для расшифровки установите сертификат «Контур»: «Записи и TLS». Без него приложения с расшифровкой покажут ошибки.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        Row(verticalAlignment = Alignment.CenterVertically) {
            val total = routes.sumOf { it.apps.size }
            Text(if (total == routes.size) "Приложения: $total" else "Карточек: ${routes.size} · приложений: $total",
                Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
            FilledTonalButton(onClick = { addInto = null; addApp = true }) {
                Icon(Icons.Rounded.Add, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Добавить")
            }
        }
        if (routes.isEmpty()) Text("Нажмите «Добавить», отметьте приложения и выберите, как им выходить в сеть.", style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), state = list, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(routes, key = { it.id }) { route ->
                // Результаты и счётчики относятся только к набору серверов, с которым запущен туннель.
                val appliedCard = appliedRoutes.firstOrNull { it.id == route.id && it.enabled && it.assigned }
                val pendingCard = AppRoutePresentation.cardPending(route, appliedCard, appliedKnown)
                val actualServer = appliedCard?.let { servers[state.health[route.id]?.serverId ?: it.effectiveServerId] }
                val currentRoute = if (!pendingCard) null else when {
                    appliedCard == null -> "вне туннеля"
                    blockedNow -> "сеть закрыта"
                    appliedCard.smartDns != null -> "Smart DNS"
                    appliedCard.direct -> "напрямую"
                    actualServer != null && dpi.identifies(actualServer) -> "локальный DPI"
                    actualServer != null -> actualServer.protocol.wire.uppercase()
                    else -> "прежний сервер"
                }
                val live = on && route.enabled && appliedCard != null && appliedCard.chain() == route.chain() && appliedCard.smartDns == route.smartDns
                val health = if (live) state.health[route.id] else null
                val server = servers[health?.serverId ?: route.serverId]
                val check: (() -> Unit)? = when {
                    route.smartDns != null && live -> ({ AppRouteService.checkNow(context) })
                    route.direct -> null
                    live -> ({ AppRouteService.checkNow(context) })
                    server != null && !scan.running -> ({ if (!engine.recheck(longArrayOf(server.id))) toast(context, "Дождитесь окончания проверки в сканере") })
                    else -> null
                }
                fun change(transform: (AppRoute) -> AppRoute) = save(routes.map { if (it.id == route.id) transform(it) else it })
                AppCardView(route, servers,
                    live = if (live) LiveCard(health, state.siteHealth[route.id], state.traffic[route.id] ?: AppTraffic(), state.suggest[route.id] ?: 0L,
                        route.smartDns?.let { state.dnsTraffic[it.providerId] }) else null,
                    pending = pendingCard,
                    pendingActual = currentRoute,
                    open = openCard == route.id,
                    dpi = dpi,
                    onToggle = { onOpenCard(if (openCard == route.id) "" else route.id) },
                    onEnabled = { v -> change { it.copy(enabled = v) } },
                    onDelete = { save(routes.filter { it.id != route.id }) },
                    onServers = { pickSaved(route.id, false) },
                    onCloudWarp = { cloudWarpOf = route.id },
                    onLocalDpi = { dpi.availablePort()?.let { port -> pickLocalDpi(route, port) } },
                    onDirect = { change { it.copy(serverId = AppRoutes.DIRECT, reserve = emptyList(), smartDns = null) } },
                    onSmartDns = { smartDnsOf = route.id },
                    onRecord = { change { it.copy(record = !it.record) } },
                    onDecrypt = { change { it.copy(decrypt = !it.decrypt) } },
                    onSites = { sitesOf = route.id },
                    onAds = { adsOf = route.id },
                    checkTitle = if (scan.running && !live) "Проверка…" else "Проверить",
                    onCheck = check,
                    onSuggest = { id -> change { it.copy(serverId = id, reserve = emptyList()) }; toast(context, "Сервер выбран. Нажмите «Применить» вверху") },
                    onReturnPrimary = { if (changed) launch() else AppRouteService.returnPrimary(context, route.id) },
                    onAddApps = { addInto = route.id; addApp = true },
                    onSplitApp = { pkg -> save(AppRoutes.splitApp(routes, route.id, pkg)) },
                    onRemoveApp = { pkg -> save(AppRoutes.removeApp(routes, route.id, pkg)) })
            }
        }
    }

    if (addApp) ContourSheet(onDismissRequest = { addApp = false }, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        val target = routes.firstOrNull { it.id == addInto }
        val used = routes.flatMap { it.packages }.toSet()
        AddAppsPanel(apps.filter { it.pkg !in used }, { chosen, together ->
            val refs = chosen.map { AppRef(it.pkg, it.label) }
            addApp = false
            if (target != null) save(AppRoutes.addApps(routes, target.id, refs))
            else {
                val cards = AppRoutes.newCards(routes, refs, together)
                save(routes + cards)
                cards.firstOrNull()?.let { first ->
                    onOpenCard(first.id)
                    toast(context, if (cards.size == 1) "Выберите «Через сервер» или «Напрямую»" else "Откройте карточки и выберите режим")
                }
            }
        }, Modifier.fillMaxHeight(.90f), intoCard = target?.title, loading = availableApps == null, close = { addApp = false })
    }

    cloudWarpOf?.let { id ->
        val profiles by engine.query(emptyList<ServerRecord>()) { db.cloudWarpProfiles() }
        CloudWarpDialog(engine, profiles, on, { cloudWarpOf = null }) { server ->
            save(routes.map { route -> if (route.id == id) route.withChain(listOf(server))
                .copy(autoReserve = false, anyCountry = false, rotateMinutes = 0) else route })
        }
    }
    routes.firstOrNull { it.id == smartDnsOf }?.let { card ->
        AppSmartDnsDialog(card.smartDns, card.packages, { smartDnsOf = null }) { policy ->
            save(routes.map { if (it.id == card.id) it.copy(smartDns = policy, decrypt = false) else it })
            smartDnsOf = null
        }
    }

    if (savedProfile) RetiredProfilePanel(engine, routes, apps, { savedProfile = false }, ::save)

    if (recordsOpen) RecordsSheet(state, routes, certificateMissing) { recordsOpen = false }

    routes.firstOrNull { it.id == adsOf }?.let { card ->
        AdsSheet(card, live = on && state.tapped, applied = appliedRoutes.firstOrNull { it.id == card.id && it.enabled && it.assigned },
            saving = pendingWrite != null, saveFailed = saveFailed,
            onApply = { adsOf = null; launch() }, onDismiss = { adsOf = null },
            onSave = { next -> save(routes.map { if (it.id == next.id) next else it }) })
    }

    routes.firstOrNull { it.id == sitesOf }?.let { card ->
        SitesSheet(card, servers[card.siteServer], onDismiss = { sitesOf = null },
            onSave = { next -> save(routes.map { if (it.id == next.id) next else it }) },
            onPick = { next -> save(routes.map { if (it.id == next.id) next else it }); sitesOf = null; pickSaved(next.id, true) })
    }

}

internal fun AppRoute.withChain(ids: List<Long>): AppRoute {
    val unique = ids.distinct()
    return copy(serverId = unique.firstOrNull() ?: 0, reserve = unique.drop(1).take(AppReserve.BACKUPS), smartDns = null)
}

/** Use the existing SOCKS exit, with no unexpected remote-server failover. */
internal fun AppRoute.withLocalDpi(id: Long): AppRoute = withChain(listOf(id))
    .copy(enabled = true, autoReserve = false, anyCountry = false, rotateMinutes = 0)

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
        "${r.packages.joinToString("+")} вкл=${r.enabled} запись=${r.record} расшифровка=${r.decrypt} сайтов=${r.sites.size} " +
            if (r.direct) "напрямую" else if (s == null) "без сервера" else "${s.protocol.wire} ${s.country} ${s.status.name}"
    }
    val core = runCatching {
        val process = ProcessBuilder("logcat", "-d", "-t", "2000", "-v", "time").redirectErrorStream(true).start()
        val lines = process.inputStream.bufferedReader().use { it.readLines() }
        process.destroy()
        lines.filter { it.contains("GoLog") }.takeLast(120).joinToString("\n") { AppRoutes.redact(it).take(260) }
    }.getOrElse { "журнал недоступен: ${it.javaClass.simpleName}" }
    return listOf(
        "«Контур» маршруты по приложениям · Android ${Build.VERSION.SDK_INT} · ${Build.MANUFACTURER} ${Build.MODEL}",
        "Состояние: ${state.phase.name} ${state.message} · не опознано ${state.unknown}",
        cards,
        "Выходы (без секретов):", routes.mapNotNull { engine.server(it.serverId) }.distinctBy { it.id }.filter { it.engine == Engine.XRAY }.joinToString("\n") { sv ->
            runCatching { AppRoutes.describe(AppRouteConfig.outbound(sv, null)).toString().take(1500) }.getOrElse { "${sv.protocol.wire}: ${it.message}" }
        },
        "Проверки:", state.health.entries.joinToString("\n") { "${it.key}: сервер ${it.value.serverId} ${it.value.text}" },
        "Счётчики:", state.traffic.entries.joinToString("\n") { "${it.key}: ${it.value.connections} соед., ${it.value.down}/${it.value.up} байт" },
        "События:", AppRouteService.journal().takeLast(80).joinToString("\n"),
        "Ядро Xray:", core
    ).joinToString("\n")
}

internal fun serverLine(s: ServerRecord) = listOfNotNull(
    s.status.title,
    s.protocol.title,
    when { s.engine != Engine.NATIVE -> null; s.https == true -> "HTTPS ✓"; s.https == false -> "без HTTPS"; else -> "HTTPS не проверен" },
    if (s.latencyMs >= 0) "${s.latencyMs} мс" else null,
    if (s.checkedAt > 0) "проверен ${stamp(s.checkedAt)}" else null,
    s.country.ifBlank { null },
    if (s.exitIp.isNotBlank()) "выход ${s.exitIp}" else null,
    if (s.protocol == Protocol.HTTP || s.protocol == Protocol.HTTPS) "без UDP" else null
).joinToString(" · ")
