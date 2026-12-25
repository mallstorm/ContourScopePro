@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package ms.contour.scope.accessdiagnostics

import ms.contour.scope.diagnostics.*

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import ms.contour.scope.ip.IpTrace
import ms.contour.scope.ip.IpTools
import ms.contour.scope.smartdns.DnsProfile
import ms.contour.scope.smartdns.SmartDnsClient
import ms.contour.scope.uce.ScanNetworkBinding
import java.time.Instant

private data class MeasuredService(val title: String, val hosts: List<HostProbe>)
private data class TestNetwork(val network: Network, val label: String, val vpn: Boolean, val direct: Boolean)
private data class DnsReference(val ips: List<String>, val details: String)

private fun currentNetwork(manager: ConnectivityManager, direct: Boolean): TestNetwork? {
    val active = manager.activeNetwork
    val activeCaps = active?.let(manager::getNetworkCapabilities)
    val net = if (direct && activeCaps?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true)
        ScanNetworkBinding.select(manager)?.network ?: return null else active ?: return null
    val caps = manager.getNetworkCapabilities(net) ?: return null
    val vpn = caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
    if (direct && vpn) return null
    val kind = when {
        vpn -> "VPN"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> "Wi-Fi"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> "Мобильная сеть"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> "Ethernet"
        else -> "Другая сеть"
    }
    val privateDns = manager.getLinkProperties(net)?.isPrivateDnsActive == true
    return TestNetwork(net, "${if (direct) "Прямая" else "Текущая"} · $kind · Private DNS: ${if (privateDns) "вкл." else "выкл."}", vpn, direct)
}

@Composable
internal fun BlockingScreen() {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val manager = remember(context) { context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager }
    val scope = rememberCoroutineScope()
    var section by rememberSaveable { mutableIntStateOf(0) }
    var input by rememberSaveable { mutableStateOf("") }
    var selected by rememberSaveable { mutableStateOf(ArrayList<String>()) }
    var control by rememberSaveable { mutableStateOf(true) }
    var dnsReference by rememberSaveable { mutableStateOf(false) }
    var direct by rememberSaveable { mutableStateOf(false) }
    var autoTrace by rememberSaveable { mutableStateOf(true) }
    var scanning by remember { mutableStateOf(false) }
    var traceRunning by remember { mutableStateOf(false) }
    var measured by remember { mutableStateOf(emptyList<MeasuredService>()) }
    var reference by remember { mutableStateOf(emptyList<MeasuredService>()) }
    var comparisonRun by remember { mutableStateOf(false) }
    var referenceLabel by remember { mutableStateOf("") }
    var lastSelection by remember { mutableStateOf(emptyList<Service>()) }
    var lastControl by remember { mutableStateOf(true) }
    var lastDnsReference by remember { mutableStateOf(false) }
    var measuredOn by remember { mutableStateOf<TestNetwork?>(null) }
    var stamp by remember { mutableStateOf("") }
    var message by remember { mutableStateOf("") }
    var scan by remember { mutableStateOf<Job?>(null) }
    var trace by remember { mutableStateOf<Job?>(null) }
    var traceIp by remember { mutableStateOf("") }
    var traceNote by remember { mutableStateOf("") }
    var traceMode by remember { mutableStateOf("") }
    var pings by remember { mutableStateOf(emptyList<PingEvidence>()) }
    var totalHosts by remember { mutableIntStateOf(0) }
    var doneHosts by remember { mutableIntStateOf(0) }
    val live = remember { mutableStateMapOf<String, String>() }
    val dnsRefs = remember { mutableStateMapOf<String, DnsReference>() }
    val hops = remember { mutableStateListOf<IpTools.Hop>() }
    val presetGroups = remember { ServiceCatalog.all.groupBy(Service::group) }
    var group by rememberSaveable { mutableStateOf("ИИ") }
    var advanced by rememberSaveable { mutableStateOf(false) }
    val rawTargets = input.split(',', '\n', ';').map { it.trim() }.filter { it.isNotEmpty() }
    val targets = rawTargets.mapNotNull { ProbeTarget.parse(it) }.distinctBy { it.endpoint }
    val inputValid = rawTargets.size <= 12 && rawTargets.all { ProbeTarget.parse(it) != null }
    val busy = scanning || traceRunning

    fun unchanged(net: TestNetwork) = currentNetwork(manager, net.direct)?.network == net.network

    fun runPath(ip: String, port: Int, includeTrace: Boolean = true) {
        if (scanning || traceRunning) return
        val net = measuredOn ?: return
        if (!unchanged(net)) { message = "Сеть изменилась. Сначала повторите проверку."; return }
        hops.clear(); pings = emptyList(); traceIp = ip; traceNote = ""
        traceMode = "ICMP · привязка к сети"
        traceRunning = true
        trace = scope.launch {
            val job = currentCoroutineContext().job
            fun guard() { job.ensureActive(); if (!unchanged(net)) throw CancellationException("Сеть сменилась") }
            try {
                pings = withContext(Dispatchers.IO) { DiagnosticPing.run(net.network, ip, port, ::guard) }
                if (includeTrace) traceNote = withContext(Dispatchers.IO) {
                    IpTrace.run(ip, net.network,
                        onHop = { hop -> scope.launch { if (traceRunning && traceIp == ip) hops += hop } },
                        cancelled = { !job.isActive || !unchanged(net) },
                        vpnSelected = net.vpn || (net.direct && manager.activeNetwork != net.network),
                        onSystemFallback = { scope.launch { if (traceRunning) traceMode = "ICMP · стандартный маршрут Android" } })
                }
                if (!unchanged(net)) traceNote = "Сеть сменилась, измерение остановлено."
            } catch (e: CancellationException) {
                traceNote = "Измерение остановлено."; throw e
            } catch (_: Exception) { traceNote = "Измерение недоступно на этом устройстве." }
            finally { traceRunning = false }
        }
    }

    fun start(services: List<Service>, forComparison: Boolean = false) {
        if (busy || services.isEmpty()) return
        val net = currentNetwork(manager, direct)
        if (net == null) {
            message = if (direct) "Не удалось однозначно выбрать физическую сеть. Выберите текущую сеть или отключите VPN." else "Нет активной сети."
            return
        }
        comparisonRun = forComparison
        if (!forComparison) {
            reference = emptyList(); referenceLabel = ""; lastControl = control; lastDnsReference = dnsReference
        }
        lastSelection = services
        measured = emptyList(); live.clear(); dnsRefs.clear()
        hops.clear(); pings = emptyList(); traceIp = ""; traceNote = ""; traceMode = ""
        measuredOn = net; stamp = Instant.now().toString()
        scanning = true; message = ""; section = 1; doneHosts = 0
        val plans = if (lastControl) listOf(Service("Контроль сети", "", listOf(ServiceCatalog.control))) + services else services
        totalHosts = plans.sumOf { it.targets.size }
        scan = scope.launch {
            var finished = false
            try {
                val limit = Semaphore(4)
                coroutineScope {
                    plans.map { service ->
                        async {
                            val hosts = coroutineScope {
                                service.targets.map { target ->
                                    async {
                                        val key = "${service.title}:${target.endpoint}"
                                        live[key] = "${target.host} · ожидание"
                                        val (host, dns) = withContext(Dispatchers.IO) {
                                            limit.withPermit {
                                                val job = currentCoroutineContext().job
                                                fun guard() { job.ensureActive(); if (!unchanged(net)) throw CancellationException("Сеть сменилась") }
                                                scope.launch { if (scanning && key in live) live[key] = "${target.host} · DNS…" }
                                                val probe = BlockingProbe.probe(target, { net.network.getAllByName(it).toList() },
                                                    { net.network.socketFactory.createSocket() }, ::guard,
                                                    onStep = { ip, step -> scope.launch {
                                                        if (scanning && key in live) live[key] = "${target.host}${ip?.let { " · $it" }.orEmpty()} · ${stepLine(step)}"
                                                    } })
                                                guard()
                                                val alternate = if (lastDnsReference && service.title != "Контроль сети") {
                                                    val row = SmartDnsClient.resolve(net.network,
                                                        DnsProfile("ref-cloudflare", "Cloudflare", "https://cloudflare-dns.com/dns-query", null), target.host)
                                                    guard()
                                                    DnsReference(row.ips.mapNotNull { it.hostAddress }, row.details)
                                                } else null
                                                probe to alternate
                                            }
                                        }
                                        if (dns != null) dnsRefs[host.target.endpoint] = dns
                                        live.remove(key); doneHosts++
                                        host
                                    }
                                }.awaitAll()
                            }
                            measured = measured + MeasuredService(service.title, hosts)
                        }
                    }.awaitAll()
                }
                if (!unchanged(net)) throw CancellationException("Сеть сменилась")
                finished = true
            } catch (e: CancellationException) {
                message = "Проверка остановлена или сеть сменилась. Сохранены завершённые замеры."; throw e
            } catch (_: Exception) {
                message = "Проверка прервалась. Сохранены завершённые замеры."
            } finally { scanning = false; live.clear() }
            if (finished && autoTrace && services.sumOf { it.targets.size } == 1) {
                measured.firstOrNull { it.title != "Контроль сети" }?.hosts?.firstOrNull()?.let { probe ->
                    probe.addresses.firstOrNull()?.let { runPath(it.ip, probe.target.port) }
                }
            }
        }
    }

    Column(Modifier.fillMaxSize()) {
        Surface(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
            color = MaterialTheme.colorScheme.surfaceContainerHigh, shape = MaterialTheme.shapes.large) {
            Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Text("Диагностика доступа", style = MaterialTheme.typography.headlineSmall)
                Text(measuredOn?.label ?: currentNetwork(manager, direct)?.label ?: "Сеть не определена",
                    color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelMedium)
                Text("DNS → TCP → TLS → HTTP", style = MaterialTheme.typography.titleSmall)
                if (scanning) {
                    LinearProgressIndicator(progress = { doneHosts.toFloat() / totalHosts.coerceAtLeast(1) }, modifier = Modifier.fillMaxWidth())
                    Text("Проверено $doneHosts / $totalHosts узлов", style = MaterialTheme.typography.bodySmall)
                    TextButton(onClick = { scan?.cancel() }) { Text("Остановить") }
                } else if (traceRunning) {
                    LinearProgressIndicator(Modifier.fillMaxWidth())
                    Text("Измерение пути к $traceIp", style = MaterialTheme.typography.bodySmall)
                    TextButton(onClick = { trace?.cancel() }) { Text("Остановить") }
                }
            }
        }
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            listOf("Проверка", "Результат", "Справка").forEachIndexed { i, label ->
                FilterChip(selected = section == i, onClick = { section = i }, label = { Text(label, maxLines = 1) }, modifier = Modifier.weight(1f))
            }
        }
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(10.dp), contentPadding = PaddingValues(12.dp)) {
            if (section == 0) {
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text("Сеть измерения", style = MaterialTheme.typography.titleMedium)
                            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                FilterChip(!direct, { direct = false }, label = { Text("Текущая сеть") }, enabled = !busy)
                                FilterChip(direct, { direct = true }, label = { Text("Напрямую") }, enabled = !busy)
                            }
                            Text(if (direct) "Измерения через физическую сеть, если она однозначно определена; может идти мимо VPN."
                                else "Используется текущая сеть Android, включая VPN. Настройки не меняются.", style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(7.dp)) {
                            Text("Выберите приложения и сервисы", style = MaterialTheme.typography.titleMedium)
                            FlowRow(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                                presetGroups.keys.forEach { title -> FilterChip(group == title, { group = title }, label = { Text(title) }) }
                            }
                            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                presetGroups[group].orEmpty().forEach { service ->
                                    FilterChip(service.title in selected, {
                                        selected = ArrayList(if (service.title in selected) selected - service.title else selected + service.title)
                                    }, label = { Text(service.title) }, enabled = !busy)
                                }
                            }
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text("Выбрано: ${selected.size}", Modifier.weight(1f))
                                TextButton({ selected = ArrayList(ServiceCatalog.all.map { it.title }) }, enabled = !busy) { Text("Все") }
                                TextButton({ selected = ArrayList() }, enabled = !busy) { Text("Очистить") }
                            }
                            Text("Проверяются публичные узлы сервисов, а не вход в приложение.", style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text("Свои домены", style = MaterialTheme.typography.titleMedium)
                            OutlinedTextField(input, { input = it.take(3600) }, Modifier.fillMaxWidth(), enabled = !busy,
                                minLines = 2, maxLines = 4, label = { Text("До 12 доменов") }, placeholder = { Text("chatgpt.com\nyoutube.com") },
                                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri), isError = !inputValid,
                                supportingText = { Text("По одному на строку или через запятую. Без пути, паролей и параметров.") })
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Checkbox(control, { control = it }, enabled = !busy)
                                Text("Проверить контрольный сайт")
                            }
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Checkbox(autoTrace, { autoTrace = it }, enabled = !busy)
                                Text("Пинг и трассировка одного адреса")
                            }
                            TextButton({ advanced = !advanced }) { Text(if (advanced) "Скрыть расширенные" else "Расширенные параметры") }
                            if (advanced) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    Checkbox(dnsReference, { dnsReference = it }, enabled = !busy)
                                    Text("Сравнить DNS с Cloudflare (DoH)")
                                }
                                Text("Контрольный DNS получает только выбранные домены. Результаты остаются на устройстве.", style = MaterialTheme.typography.bodySmall)
                            }
                        }
                    }
                    Button(onClick = {
                        val catalog = ServiceCatalog.all.filter { it.title in selected }
                        val seen = catalog.flatMap { it.targets }.map { it.endpoint }.toSet()
                        val custom = targets.filterNot { it.endpoint in seen }.map { Service(it.endpoint, "Свои", listOf(it)) }
                        start(catalog + custom)
                    }, enabled = !busy && inputValid && (selected.isNotEmpty() || targets.isNotEmpty()), modifier = Modifier.fillMaxWidth()) {
                        Text("Проверить · ${selected.size} сервисов / ${targets.size} доменов")
                    }
                    if (reference.isNotEmpty()) OutlinedButton(onClick = { start(lastSelection, true) }, enabled = !busy,
                        modifier = Modifier.fillMaxWidth()) { Text("Повторить сохранённый набор для сравнения") }
                    if (message.isNotBlank()) Text(message, color = MaterialTheme.colorScheme.error)
                }
            } else if (section == 1) {
                if (measured.isEmpty() && !scanning) item { Text("Выберите сервисы или домены и запустите проверку.", style = MaterialTheme.typography.bodyMedium) }
                if (scanning && live.isNotEmpty()) item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp)) {
                            Text("Ход проверки", style = MaterialTheme.typography.titleMedium)
                            live.values.take(8).forEach { Text(it, style = MaterialTheme.typography.bodySmall) }
                        }
                    }
                }
                if (message.isNotBlank()) item { Text(message, color = MaterialTheme.colorScheme.primary) }
                if (measured.isNotEmpty()) item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            val tested = measured.filter { it.title != "Контроль сети" }.flatMap { it.hosts }
                            val good = tested.count { BlockingProbe.assess(it) == Assessment.REACHABLE }
                            Text("$good / ${tested.size} узлов ответили без выявленной сетевой ошибки", style = MaterialTheme.typography.titleMedium)
                            val ctrl = measured.firstOrNull { it.title == "Контроль сети" }?.hosts?.firstOrNull()
                            if (ctrl != null) Text(if (BlockingProbe.assess(ctrl) == Assessment.REACHABLE) "Контроль сети: отвечает"
                                else "Контроль сети: сбой. Возможна общая проблема подключения.", style = MaterialTheme.typography.bodySmall)
                            Text(stamp, style = MaterialTheme.typography.labelSmall)
                            if (reference.isEmpty()) OutlinedButton(onClick = {
                                reference = measured; referenceLabel = "${measuredOn?.label.orEmpty()} · $stamp"; section = 0
                            }, enabled = !busy, modifier = Modifier.fillMaxWidth()) { Text("Сохранить замер для сравнения") }
                            else {
                                Text("Первый замер: $referenceLabel", style = MaterialTheme.typography.labelSmall)
                                Text("Смените сеть либо выберите другой маршрут на вкладке «Проверка», затем повторите тест.", style = MaterialTheme.typography.bodySmall)
                            }
                            if (reference.isNotEmpty()) OutlinedButton(onClick = { start(lastSelection, true) }, enabled = !busy,
                                modifier = Modifier.fillMaxWidth()) { Text("Повторить тот же набор") }
                            OutlinedButton(onClick = {
                                val output = buildString {
                                    appendLine(stamp)
                                    append(BlockingProbe.report(measuredOn?.label.orEmpty(), measured.flatMap { it.hosts }))
                                    dnsRefs.forEach { (endpoint, dns) -> appendLine("Контроль DNS $endpoint: ${dns.ips.joinToString()} · ${dns.details}") }
                                    if (comparisonRun && reference.isNotEmpty()) {
                                        appendLine("Первый замер: $referenceLabel"); append(BlockingProbe.report(referenceLabel, reference.flatMap { it.hosts }))
                                    }
                                    if (traceIp.isNotEmpty()) {
                                        appendLine("Маршрут к $traceIp · $traceMode"); pings.forEach { appendLine(it.text) }
                                        hops.forEach { appendLine(hopLine(it)) }; appendLine(traceNote)
                                    }
                                }
                                clipboard.setText(AnnotatedString(output)); message = "Отчёт скопирован."
                            }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать отчёт") }
                        }
                    }
                }
                items(measured, key = { "measurement:${it.title}" }) { service ->
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(7.dp)) {
                            Text(service.title, style = MaterialTheme.typography.titleMedium)
                            service.hosts.forEach { probe ->
                                HorizontalDivider()
                                Text(probe.target.host, style = MaterialTheme.typography.titleSmall)
                                if (probe.target.label.isNotBlank()) Text(probe.target.label, style = MaterialTheme.typography.labelSmall)
                                val insight = BlockingExplanation.explain(probe)
                                Surface(color = if (BlockingProbe.assess(probe) == Assessment.REACHABLE) MaterialTheme.colorScheme.primaryContainer
                                    else MaterialTheme.colorScheme.errorContainer, shape = MaterialTheme.shapes.medium) {
                                    Column(Modifier.fillMaxWidth().padding(9.dp)) {
                                        Text(insight.title, style = MaterialTheme.typography.titleSmall)
                                        Text(insight.reason, style = MaterialTheme.typography.bodySmall)
                                        Text(insight.action, style = MaterialTheme.typography.labelMedium)
                                    }
                                }
                                val first = reference.takeIf { comparisonRun }?.firstOrNull { it.title == service.title }?.hosts?.firstOrNull { it.target == probe.target }
                                first?.let { prior ->
                                    Text("Первый замер: ${BlockingExplanation.explain(prior).title}", style = MaterialTheme.typography.bodySmall)
                                    BlockingProbe.compare(probe, prior)?.let { Text(it, color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.bodySmall) }
                                    BlockingProbe.compare(prior, probe)?.let { Text("Различие: $it", color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.bodySmall) }
                                }
                                Text(stepLine(probe.dns), style = MaterialTheme.typography.bodySmall)
                                dnsRefs[probe.target.endpoint]?.let { dns ->
                                    Text("Cloudflare DoH: ${dns.ips.joinToString().ifBlank { "нет IP" }} · ${dns.details}", style = MaterialTheme.typography.labelSmall)
                                    Text(BlockingExplanation.dnsDifference(probe.dns, dns.ips), style = MaterialTheme.typography.bodySmall)
                                }
                                if (probe.omitted > 0) Text("Пропущено IP: ${probe.omitted}", style = MaterialTheme.typography.labelSmall)
                                probe.addresses.forEach { address ->
                                    Text("${if (address.ipv6) "IPv6" else "IPv4"} · ${address.ip}", style = MaterialTheme.typography.labelMedium)
                                    listOf(Stage.TCP, Stage.TLS, Stage.HTTP).filter { it != Stage.TLS || probe.target.secure }.forEach { stage ->
                                        val step = address.steps.firstOrNull { it.stage == stage }
                                        Text(step?.let(::stepLine) ?: "$stage · не выполнялся", style = MaterialTheme.typography.bodySmall,
                                            color = if (step != null && step.reading != Reading.OK) MaterialTheme.colorScheme.error
                                            else MaterialTheme.colorScheme.onSurface)
                                    }
                                    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                        TextButton(onClick = { runPath(address.ip, probe.target.port, false) }, enabled = !busy) { Text("Пинг") }
                                        TextButton(onClick = { runPath(address.ip, probe.target.port) }, enabled = !busy) { Text("Маршрут") }
                                    }
                                    if (traceIp == address.ip) {
                                        pings.forEach { Text(it.text, style = MaterialTheme.typography.bodySmall) }
                                        if (hops.isNotEmpty()) {
                                            Text("$traceMode. Молчание узла не означает разрыв HTTPS.", style = MaterialTheme.typography.bodySmall)
                                            hops.forEach { Text(hopLine(it), style = MaterialTheme.typography.labelSmall) }
                                            if (!traceRunning) hops.lastOrNull { it.address.isNotBlank() }?.let {
                                                Text("Последний ответивший переход: ${it.ttl}. ${it.address}", style = MaterialTheme.typography.bodySmall)
                                            }
                                        }
                                        if (traceNote.isNotBlank()) Text(traceNote, style = MaterialTheme.typography.bodySmall)
                                    }
                                }
                            }
                        }
                    }
                }
            } else {
                item { Text("Как понимать результаты", style = MaterialTheme.typography.titleLarge) }
                items(BlockingExplanation.help, key = { it.first }) { (title, description) ->
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp)) { Text(title, style = MaterialTheme.typography.titleMedium); Spacer(Modifier.height(4.dp)); Text(description) }
                    }
                }
                item { Text("Методика: OONI Web Connectivity · ooni.org/support/interpreting-ooni-data/. Это локальная диагностика, не полный клиент OONI.", style = MaterialTheme.typography.bodySmall) }
            }
        }
    }
}

private fun hopLine(hop: IpTools.Hop) =
    "${hop.ttl}. ${hop.address.ifBlank { "нет ICMP-ответа" }}${if (hop.ms > 0) " · ${hop.ms.toInt()} мс" else ""}${if (hop.reached) " · назначение" else ""}"

private fun stepLine(step: ProbeStep) = "${step.stage} · ${when (step.reading) {
    Reading.OK -> "ответ"
    Reading.NO_ADDRESS -> "нет адреса"
    Reading.TIMEOUT -> "тайм-аут"
    Reading.NO_ROUTE -> "нет маршрута"
    Reading.REFUSED -> "соединение отклонено"
    Reading.RESET -> "сброс соединения"
    Reading.TLS_CERTIFICATE -> "сертификат не прошёл проверку"
    Reading.TLS_FAILURE -> "ошибка рукопожатия"
    Reading.INVALID_HTTP -> "нет корректной строки HTTP"
    Reading.ERROR -> "ошибка"
    Reading.NON_PUBLIC -> "нет публичного адреса"
}} · ${step.ms} мс${if (step.detail.isNotBlank()) " · ${step.detail}" else ""}"

