package pro.sitescope.app.uce

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.delay
import pro.sitescope.app.ui.Pill
import pro.sitescope.app.ui.SoftCard
import pro.sitescope.app.ui.tones

@Composable
private fun Metric(label: String, value: String, modifier: Modifier) = SoftCard(modifier, padding = 8.dp) {
    Text(value, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
    Text(label, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1)
}

@Composable
private fun Line(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)

internal fun flag(country: String): String =
    if (country.length != 2 || !country.all { it in 'A'..'Z' }) country
    else country.map { String(Character.toChars(0x1F1E6 + (it - 'A'))) }.joinToString("") + " " + country

private fun duration(from: Long, now: Long): String {
    if (from <= 0) return "—"
    val s = (now - from) / 1000
    return "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60)
}

@Composable
internal fun ConnectionTab(engine: UceEngine, onServers: () -> Unit) {
    val snapshot by engine.connections.state.collectAsStateWithLifecycle()
    var mode by remember { mutableStateOf(engine.config.mode.takeIf { it != UceMode.SCANNER } ?: UceMode.PROXY) }
    var settings by remember { mutableStateOf(engine.config.connection) }
    val connect = rememberConnector(engine)
    val t = tones
    val active = snapshot.state != ConnectionState.DISCONNECTED && snapshot.state != ConnectionState.FAILED
    val working by engine.query(0) { db.count(Category.WORKING) }
    val countries by engine.query(emptyList<String>()) { db.candidates(500).map { it.country }.filter { it.isNotEmpty() }.distinct().sorted() }
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    val context = androidx.compose.ui.platform.LocalContext.current
    var guard by remember { mutableStateOf(pro.sitescope.app.vpn.VpnSettings.leakGuard(context)) }
    var holding by remember { mutableStateOf(pro.sitescope.app.vpn.VpnSettings.leakHolding(context)) }
    var restore by remember { mutableStateOf(engine.config.restoreConnection) }
    val reserved by engine.query(0, snapshot.server?.id) { db.count(Category.RESERVE) }
    val favorite by engine.query(0L) { db.page(Category.FAVORITE, limit = 100).filter { !it.blocked }.maxByOrNull { it.score }?.id ?: 0L }
    val lastKnown by engine.query(false, snapshot.state) { config.lastServerId > 0 && server(config.lastServerId) != null }
    LaunchedEffect(Unit) { while (true) { now = System.currentTimeMillis(); holding = pro.sitescope.app.vpn.VpnSettings.leakHolding(context); delay(1000) } }
    fun apply(value: ConnectionSettings) { settings = value; engine.config.connection = value }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SoftCard(color = when (snapshot.state) { ConnectionState.CONNECTED -> t.goodSoft; ConnectionState.FAILED -> t.badSoft; ConnectionState.DISCONNECTED -> MaterialTheme.colorScheme.surfaceContainerLowest; else -> t.warnSoft }) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(snapshot.state.title, style = MaterialTheme.typography.titleLarge)
                    Line(snapshot.server?.let { listOf(flag(it.country), it.protocol.title, it.endpoint, if (it.score > 0) "рейтинг ${it.score}" else "").filter { v -> v.isNotEmpty() }.joinToString(" · ") }
                        ?: "Рабочих серверов в базе: $working")
                    if (active) Line("Ротация: ${settings.rotation.title}" + (if (settings.rotation == RotationMode.TIMED) " ${settings.rotationMinutes} мин" else "") + " · в резерве $reserved")
                }
                if (active) Button(onClick = { engine.disconnect() }, colors = ButtonDefaults.buttonColors(containerColor = t.bad)) { Text("Отключить") }
                else Button(onClick = { engine.config.mode = mode; connect(mode, 0) }, enabled = working > 0) { Text("Подключить") }
            }
            if (snapshot.message.isNotEmpty()) Line(snapshot.message)
            if (active) {
                Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Metric("задержка", if (snapshot.latencyMs < 0) "—" else "${snapshot.latencyMs} мс", Modifier.weight(1f))
                    Metric("выходной IP", snapshot.exitIp.ifEmpty { "—" }, Modifier.weight(1.4f))
                    Metric("время", duration(snapshot.connectedAt, now), Modifier.weight(1f))
                }
                val gateway = engine.gateway
                Line(if (snapshot.mode == UceMode.PROXY && gateway != null) {
                    val host = if (engine.config.gateway.lan) "адрес телефона в сети" else "127.0.0.1"
                    "Маршрут: локальный шлюз $host · HTTP ${gateway.httpPort} · SOCKS5 ${gateway.socksPort}. Остальные приложения идут напрямую, пока не настроены на шлюз."
                } else "Маршрут: Android VPN. Список приложений меняется после отключения.")
                OutlinedButton(onClick = { engine.nextServer() }) { Text("Сменить сервер") }
            }
        }
        ChipRow { listOf(UceMode.PROXY, UceMode.VPN).forEach { m -> Chip(m.title, mode == m, !active) { mode = m; engine.config.mode = m } } }
        if (!active) ChipRow {
            AssistChip(onClick = { engine.config.mode = mode; connect(mode, engine.config.lastServerId) }, enabled = lastKnown, label = { Text("К последнему") })
            AssistChip(onClick = { engine.config.mode = mode; connect(mode, favorite) }, enabled = favorite > 0, label = { Text("К избранному") })
        }
        if (mode == UceMode.VPN) {
            ChipRow {
                VpnAppScope(enabled = !active)
                Chip("Защита от утечки", guard) { guard = !guard; pro.sitescope.app.vpn.VpnSettings.setLeakGuard(context, guard) }
                AssistChip(onClick = { runCatching { context.startActivity(pro.sitescope.app.VpnNetworkCoordinator.settingsIntent()) } }, label = { Text("Настройки VPN Android") })
            }
            if (holding) Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Защита держит трафик: прямого выхода нет", Modifier.weight(1f), style = MaterialTheme.typography.bodySmall, color = t.bad)
                TextButton(onClick = {
                    context.startService(android.content.Intent(context, pro.sitescope.app.HostsVpnService::class.java).setAction(pro.sitescope.app.HostsVpnService.ACTION_STOP))
                    engine.disconnect(); holding = false
                }) { Text("Снять") }
            }
        }
        ChipRow { RotationMode.entries.forEach { r -> Chip(r.title, settings.rotation == r) { apply(settings.copy(rotation = r)) } } }
        if (settings.rotation == RotationMode.TIMED) ChipRow { listOf(5, 10, 15, 30, 60).forEach { m -> Chip("$m мин", settings.rotationMinutes == m) { apply(settings.copy(rotationMinutes = m)) } } }
        ChipRow {
            Chip("Только HTTPS", settings.rules.requireHttps) { apply(settings.copy(rules = settings.rules.copy(requireHttps = !settings.rules.requireHttps))) }
            Chip("Избранные", settings.rules.favoritesOnly) { apply(settings.copy(rules = settings.rules.copy(favoritesOnly = !settings.rules.favoritesOnly))) }
            Chip("до 1000 мс", settings.rules.maxLatencyMs == 1000L) { apply(settings.copy(rules = settings.rules.copy(maxLatencyMs = if (settings.rules.maxLatencyMs == 1000L) 0 else 1000))) }
            Picker("Страна: " + settings.rules.country.ifEmpty { "любая" }, listOf("") + countries, { it.ifEmpty { "любая" } }) { apply(settings.copy(rules = settings.rules.copy(country = it))) }
            Picker("Протокол: " + (settings.rules.protocol?.title ?: "любой"), listOf<Protocol?>(null) + Protocol.entries, { it?.title ?: "любой" }) { apply(settings.copy(rules = settings.rules.copy(protocol = it))) }
            Picker("Рейтинг от: ${settings.rules.minScore}", listOf(0, 30, 50, 70, 85), { it.toString() }) { apply(settings.copy(rules = settings.rules.copy(minScore = it))) }
            Picker("Анонимность: " + if (settings.rules.minAnonymity == Anonymity.UNKNOWN) "любая" else settings.rules.minAnonymity.title, Anonymity.entries.toList(),
                { if (it == Anonymity.UNKNOWN) "любая" else "не ниже: ${it.title}" }) { apply(settings.copy(rules = settings.rules.copy(minAnonymity = it))) }
            Chip("Восстанавливать после перезапуска", restore) { restore = !restore; engine.config.restoreConnection = restore }
            Picker("Резерв: ${settings.reserveSize}", listOf(3, 5, 10, 20, 30), { it.toString() }) { apply(settings.copy(reserveSize = it)) }
        }
        SoftCard(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("История переключений и сессии", style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                TextButton(onClick = onServers) { Text("Выбрать вручную") }
            }
            val sessions by engine.query(emptyList<SessionEntry>(), snapshot.state) { db.sessions(30) }
            LazyColumn(Modifier.fillMaxSize()) {
                items(snapshot.switches) { Line(it) }
                items(sessions) { s -> Line(java.text.DateFormat.getDateTimeInstance(3, 3).format(s.startedAt) + " · " + s.mode + " · " + s.server + " · " + s.result) }
            }
        }
        Line("Бесплатные публичные серверы не заслуживают доверия: не передавайте через них пароли и платежи. При смене сервера соединение ненадолго прерывается. Защита от утечки действует в режиме VPN, пока работает приложение; полную блокировку даёт настройка Android.")
    }
}

/** Для каких приложений действует VPN. Список общий с разделом VPN приложения. */
@Composable
private fun VpnAppScope(enabled: Boolean) {
    val context = androidx.compose.ui.platform.LocalContext.current
    var targets by remember { mutableStateOf(pro.sitescope.app.vpn.VpnSettings.targetApps(context)) }
    var excluded by remember { mutableStateOf(pro.sitescope.app.vpn.VpnSettings.targetsExcluded(context)) }
    var open by remember { mutableStateOf(false) }
    val apps by produceState(emptyList<Pair<String, String>>(), open) {
        if (open && value.isEmpty()) value = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { launchableApps(context) }
    }
    AssistChip(onClick = { open = true }, enabled = enabled, label = {
        Text(when {
            targets.isEmpty() -> "VPN: все приложения"
            excluded -> "VPN: все, кроме ${targets.size}"
            else -> "VPN: только выбранные (${targets.size})"
        })
    }, leadingIcon = { Icon(Icons.Rounded.Apps, null, Modifier.size(18.dp)) })
    if (open) pro.sitescope.app.vpn.AppPicker(apps, targets, excluded, onClose = { open = false }) { chosen, except ->
        pro.sitescope.app.vpn.VpnSettings.setTargetApps(context, chosen)
        pro.sitescope.app.vpn.VpnSettings.setTargetsExcluded(context, except)
        targets = chosen; excluded = except; open = false
    }
}

internal fun launchableApps(context: android.content.Context): List<Pair<String, String>> = runCatching {
    val pm = context.packageManager
    pm.queryIntentActivities(android.content.Intent(android.content.Intent.ACTION_MAIN).addCategory(android.content.Intent.CATEGORY_LAUNCHER), 0)
        .map { it.activityInfo.packageName to (it.loadLabel(pm)?.toString() ?: it.activityInfo.packageName) }
        .filter { it.first != context.packageName }.distinctBy { it.first }.sortedBy { it.second.lowercase() }
}.getOrDefault(emptyList())

@Composable
internal fun <T> Picker(label: String, options: List<T>, title: (T) -> String, onPick: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        AssistChip(onClick = { open = true }, label = { Text(label, maxLines = 1) })
        DropdownMenu(open, { open = false }) { options.forEach { o -> DropdownMenuItem(text = { Text(title(o)) }, onClick = { open = false; onPick(o) }) } }
    }
}

@Composable
internal fun ScannerTab(engine: UceEngine, onLegacySearch: () -> Unit) {
    val progress by engine.scan.collectAsStateWithLifecycle()
    val journal by engine.journal.collectAsStateWithLifecycle()
    var performance by remember { mutableStateOf(engine.config.performance) }
    var protocols by remember { mutableStateOf(engine.config.scanProtocols) }
    val t = tones
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SoftCard(color = if (progress.running) t.infoSoft else MaterialTheme.colorScheme.surfaceContainerLowest) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Column(Modifier.weight(1f)) {
                    Text(if (progress.paused) "Пауза" else progress.stage.ifEmpty { "Сканер" }, style = MaterialTheme.typography.titleMedium)
                    Line(if (progress.running) "Маршрутизация устройства не меняется" else "«Запуск» загрузит источники и проверит новые и оставшиеся серверы")
                }
                if (progress.running) {
                    OutlinedButton(onClick = { if (progress.paused) engine.resumeScan() else engine.pauseScan() }) { Text(if (progress.paused) "Дальше" else "Пауза") }
                    Button(onClick = { engine.stopScan() }, colors = ButtonDefaults.buttonColors(containerColor = t.bad)) { Text("Стоп") }
                } else Button(onClick = { engine.scanSources() }) { Text("Запуск") }
            }
            Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Metric("источники", "${progress.sourcesDone}/${progress.sourcesTotal}", Modifier.weight(1f))
                Metric("получено", "${progress.received}", Modifier.weight(1f))
                Metric("новых", "${progress.added}", Modifier.weight(1f))
            }
            Row(Modifier.padding(top = 6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Metric("проверено", "${progress.checked}", Modifier.weight(1f))
                Metric("рабочих", "${progress.working}", Modifier.weight(1f))
                Metric("осталось", "${progress.queued + progress.active}", Modifier.weight(1f))
            }
            if (progress.running) {
                val bar = Modifier.fillMaxWidth().padding(top = 8.dp)
                if (progress.loading || progress.planned == 0) LinearProgressIndicator(bar)
                else LinearProgressIndicator(progress = { (progress.checked.toFloat() / progress.planned).coerceIn(0f, 1f) }, modifier = bar)
            }
            if (progress.planned > 0) Line("Проверено ${progress.checked} из ${progress.planned}" +
                (if (progress.loading) " · источники ещё загружаются" else progress.minutesLeft(System.currentTimeMillis())?.let { " · осталось примерно $it мин" } ?: ""))
            if (progress.throttle.isNotEmpty()) Line(progress.throttle)
            val revision by engine.revision.collectAsStateWithLifecycle()
            if (remember(revision, progress.running) { runCatching { engine.vpnPresent() }.getOrDefault(false) })
                Text("Включён VPN: проверка идёт через него, а не через вашу обычную сеть", style = MaterialTheme.typography.bodySmall, color = t.bad)
            if (progress.inconclusive > 0) Line("Без вердикта: ${progress.inconclusive} · ошибок движков: ${progress.engineErrors}")
        }
        ChipRow { Performance.entries.forEach { p -> Chip(p.title, performance == p, !progress.running) { performance = p; engine.config.performance = p } } }
        ChipRow {
            Chip("Все протоколы", protocols.isEmpty(), !progress.running) { protocols = emptySet(); engine.config.scanProtocols = protocols }
            Protocol.entries.forEach { p -> Chip(p.wire, p in protocols, !progress.running) { protocols = if (p in protocols) protocols - p else protocols + p; engine.config.scanProtocols = protocols } }
        }
        ChipRow {
            listOf("Перепроверить рабочие" to { engine.recheck(Category.WORKING) }, "Непроверенные" to { engine.recheck(Category.UNTESTED) },
                "Только недоступные" to { engine.recheckUnavailable() }, "Мёртвые" to { engine.recheck(Category.DEAD) }, "Устаревшие (>6 ч)" to { engine.recheck(Category.ALL, 6) }, "Всю базу" to { engine.recheck(Category.ALL) })
                .forEach { (title, action) -> AssistChip(onClick = { action() }, enabled = !progress.running, label = { Text(title) }) }
        }
        SoftCard(Modifier.weight(1f)) {
            Text("Журнал", style = MaterialTheme.typography.titleSmall)
            LazyColumn(Modifier.fillMaxSize()) { items(journal) { Line(it) } }
        }
        OutlinedButton(onClick = onLegacySearch, modifier = Modifier.fillMaxWidth()) { Text("Комбайн ключей: поиск по сайтам и Telegram") }
    }
}

@Composable
internal fun MonitorTab(engine: UceEngine) {
    val snapshot by engine.connections.state.collectAsStateWithLifecycle()
    val progress by engine.scan.collectAsStateWithLifecycle()
    val journal by engine.journal.collectAsStateWithLifecycle()
    val counts by engine.query(emptyList<Pair<Category, Int>>()) {
        listOf(Category.ALL, Category.WORKING, Category.UNTESTED, Category.SLOW, Category.TEMP, Category.DEAD, Category.RESERVE, Category.BLOCKED).map { it to db.count(it) }
    }
    val sources by engine.query(emptyList<Source>()) { registry.all() }
    val reserve by engine.query(emptyList<ServerRecord>()) { db.page(Category.RESERVE, limit = 30) }
    val totals by engine.query(0 to 0) { db.checkTotals() }
    var addresses by remember { mutableStateOf<UceEngine.RouteAddresses?>(null) }
    val revision by engine.revision.collectAsStateWithLifecycle()
    LaunchedEffect(snapshot.state, revision / 20) {
        addresses = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { runCatching { engine.routeAddresses(addresses == null) }.getOrNull() }
    }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        counts.chunked(4).forEach { row -> Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) { row.forEach { (c, n) -> Metric(c.title, "$n", Modifier.weight(1f)) } } }
        SoftCard {
            Line("Соединение: ${snapshot.state.title} ${snapshot.server?.endpoint.orEmpty()}")
            Line("Сканер: ${if (progress.running) "работает, в очереди ${progress.queued}, выполняется ${progress.active}, ошибок движков ${progress.engineErrors}" else "остановлен"}")
            Line("Успешных проверок: " + if (totals.first == 0) "проверок ещё не было" else "${totals.second * 100 / totals.first}% (${totals.second} из ${totals.first})")
            addresses?.let { a ->
                Line("IP интерфейса ${a.interfaceIp.ifEmpty { "—" }} · внешний IP проверок ${a.externalIp.ifEmpty { "—" }}" + if (a.vpnActive) " (через VPN)" else "")
                Line("IP VPN ${a.vpnIp.ifEmpty { "—" }} · сервер ${snapshot.server?.host ?: "—"} · выходной ${snapshot.exitIp.ifEmpty { "—" }}")
            }
            Line("Получено из источников ${sources.sumOf { it.received }} · новых ${sources.sumOf { it.unique }} · рабочих из них ${sources.sumOf { it.working }}")
            Line("Источники: " + SourceState.entries.joinToString(" · ") { s -> "${s.title} ${sources.count { it.state == s }}" })
            val excluded = engine.targets.excluded()
            Line("Тестовые ресурсы: " + if (excluded.isEmpty()) "временно исключённых нет" else "исключены " + excluded.joinToString { it.id })
        }
        SoftCard(Modifier.weight(1f)) {
            Text("Резервный пул", style = MaterialTheme.typography.titleSmall)
            if (reserve.isEmpty()) Line("Пул формируется при подключении")
            else LazyColumn(Modifier.fillMaxSize()) {
                items(reserve, key = { it.id }) { s ->
                    Row(Modifier.fillMaxWidth().padding(vertical = 3.dp), verticalAlignment = Alignment.CenterVertically) {
                        Text(s.endpoint, Modifier.weight(1f), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall, maxLines = 1)
                        Pill("${s.score} · ${s.latencyMs} мс", tones.good, tones.goodSoft)
                    }
                }
            }
        }
        SoftCard(Modifier.weight(1f)) {
            Text("События и ошибки", style = MaterialTheme.typography.titleSmall)
            LazyColumn(Modifier.fillMaxSize()) { items(journal) { Line(it) } }
        }
    }
}
