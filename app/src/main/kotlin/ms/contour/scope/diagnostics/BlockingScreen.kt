package ms.contour.scope.diagnostics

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
import java.time.Instant

private data class MeasuredService(val title: String, val hosts: List<HostProbe>)
private data class TestNetwork(val network: Network, val label: String, val vpn: Boolean)

private fun currentNetwork(manager: ConnectivityManager): TestNetwork? {
    val net = manager.activeNetwork ?: return null
    val caps = manager.getNetworkCapabilities(net) ?: return null
    val vpn = caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
    val kind = when {
        vpn -> "VPN"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> "Wi-Fi"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> "Мобильная сеть"
        caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> "Ethernet"
        else -> "Другая сеть"
    }
    val privateDns = manager.getLinkProperties(net)?.isPrivateDnsActive == true
    return TestNetwork(net, "$kind · Private DNS: ${if (privateDns) "активен" else "не активен"}", vpn)
}

@Composable
internal fun BlockingScreen() {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val manager = remember(context) { context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager }
    val scope = rememberCoroutineScope()
    var input by rememberSaveable { mutableStateOf("") }
    var selected by rememberSaveable { mutableStateOf(emptyList<String>()) }
    var control by rememberSaveable { mutableStateOf(false) }
    var scanning by remember { mutableStateOf(false) }
    var traceRunning by remember { mutableStateOf(false) }
    var measured by remember { mutableStateOf(emptyList<MeasuredService>()) }
    var reference by remember { mutableStateOf(emptyList<MeasuredService>()) }
    var comparisonRun by remember { mutableStateOf(false) }
    var referenceLabel by remember { mutableStateOf("") }
    var lastSelection by remember { mutableStateOf(emptyList<Service>()) }
    var lastControl by remember { mutableStateOf(false) }
    var measuredOn by remember { mutableStateOf<TestNetwork?>(null) }
    var stamp by remember { mutableStateOf("") }
    var message by remember { mutableStateOf("") }
    var scan by remember { mutableStateOf<Job?>(null) }
    var trace by remember { mutableStateOf<Job?>(null) }
    var traceIp by remember { mutableStateOf("") }
    var traceNote by remember { mutableStateOf("") }
    var traceMode by remember { mutableStateOf("") }
    val hops = remember { mutableStateListOf<IpTools.Hop>() }
    val presetGroups = remember { ServiceCatalog.all.groupBy(Service::group) }
    var presetOpen by rememberSaveable { mutableStateOf(false) }
    val target = ProbeTarget.parse(input)
    val busy = scanning || traceRunning

    fun start(services: List<Service>, forComparison: Boolean = false) {
        if (busy) return
        val net = currentNetwork(manager)
        if (net == null) { message = "Нет активной сети."; return }
        comparisonRun = forComparison
        if (!forComparison) { reference = emptyList(); referenceLabel = "" }
        lastSelection = services
        if (!forComparison) lastControl = control
        measured = emptyList()
        hops.clear(); traceIp = ""; traceNote = ""; traceMode = ""
        measuredOn = net
        stamp = Instant.now().toString()
        scanning = true
        message = ""
        val plans = if (lastControl) listOf(Service("Контроль", "", listOf(ServiceCatalog.control))) + services else services
        scan = scope.launch {
            try {
                val limit = Semaphore(4)
                coroutineScope {
                    plans.map { service ->
                        async {
                            val hosts = coroutineScope {
                                service.targets.map { address ->
                                    async(Dispatchers.IO) {
                                        limit.withPermit {
                                            val job = currentCoroutineContext().job
                                            BlockingProbe.probe(address, { net.network.getAllByName(it).toList() },
                                                { net.network.socketFactory.createSocket() }, { job.ensureActive() })
                                        }
                                    }
                                }.awaitAll()
                            }
                            measured = measured + MeasuredService(service.title, hosts)
                        }
                    }.awaitAll()
                }
                if (manager.activeNetwork != net.network) message = "Сеть сменилась во время теста. Результаты могут быть неполными; повторите замер."
            } catch (e: CancellationException) {
                message = "Остановлено. Показаны завершённые проверки."
                throw e
            } catch (_: Exception) {
                message = "Проверка прервалась. Показаны завершённые результаты."
            } finally { scanning = false }
        }
    }

    fun runTrace(ip: String) {
        if (busy) return
        val net = measuredOn ?: return
        if (manager.activeNetwork != net.network) {
            message = "Сеть изменилась. Сначала повторите проверку адреса."
            return
        }
        hops.clear()
        traceIp = ip
        traceNote = ""
        traceMode = "ICMP · привязка к сети"
        traceRunning = true
        trace = scope.launch {
            val job = currentCoroutineContext().job
            try {
                traceNote = withContext(Dispatchers.IO) {
                    IpTrace.run(ip, net.network,
                        onHop = { hop -> scope.launch { if (job.isActive) hops += hop } },
                        cancelled = { !job.isActive || manager.activeNetwork != net.network },
                        vpnSelected = net.vpn,
                        onSystemFallback = { scope.launch { if (job.isActive) traceMode = "ICMP · стандартный маршрут Android" } })
                }
                if (manager.activeNetwork != net.network) traceNote = "Активная сеть сменилась, трассировка остановлена."
            } catch (e: CancellationException) {
                traceNote = "Трассировка остановлена."
                throw e
            } catch (_: Exception) {
                traceNote = "Трассировка недоступна на этом устройстве."
            } finally { traceRunning = false }
        }
    }

    LazyColumn(Modifier.fillMaxSize(), verticalArrangement = Arrangement.spacedBy(10.dp), contentPadding = PaddingValues(12.dp)) {
        item {
            Text("Проверка доступа", style = MaterialTheme.typography.titleLarge)
            Text("DNS → TCP → TLS → HTTP. Тест использует текущую сеть Android, включая активный VPN. Маршрут и DNS не меняются. Результаты не публикуются.")
        }
        item {
            OutlinedTextField(input, { input = it }, Modifier.fillMaxWidth(), enabled = !busy, singleLine = true,
                label = { Text("Домен или корневой URL") }, placeholder = { Text("chatgpt.com") },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri), isError = input.isNotBlank() && target == null,
                supportingText = { Text("Без пути, параметров и логина. HTTP 80 или HTTPS 443.") })
            Button(onClick = { target?.let { start(listOf(Service(it.host, "", listOf(it)))) } },
                enabled = !busy && target != null, modifier = Modifier.fillMaxWidth()) { Text("Проверить адрес") }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(checked = control, onCheckedChange = { control = it }, enabled = !busy)
                Text("Добавить контрольный запрос к example.com")
            }
        }
        item {
            OutlinedButton(onClick = { presetOpen = !presetOpen }, modifier = Modifier.fillMaxWidth()) {
                Text(if (presetOpen) "Свернуть каталог" else "Мессенджеры, соцсети и другие сервисы")
            }
        }
        if (presetOpen) {
            presetGroups.forEach { (group, services) ->
                item(key = "catalog:$group") {
                    Text(group, style = MaterialTheme.typography.titleMedium)
                    services.forEach { s ->
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Checkbox(checked = s.title in selected, onCheckedChange = { checked ->
                                selected = if (checked) selected + s.title else selected - s.title
                            }, enabled = !busy)
                            Text(s.title, Modifier.weight(1f))
                            Text("${s.targets.size} узл.", style = MaterialTheme.typography.labelSmall)
                        }
                    }
                }
            }
            item {
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = {
                        selected = if (selected.size == ServiceCatalog.all.size) emptyList() else ServiceCatalog.all.map { it.title }
                    }, enabled = !busy, modifier = Modifier.weight(1f)) {
                        Text(if (selected.size == ServiceCatalog.all.size) "Снять выбор" else "Выбрать все")
                    }
                    Button(onClick = {
                        start(ServiceCatalog.all.filter { it.title in selected })
                        presetOpen = false
                    }, enabled = !busy && selected.isNotEmpty(), modifier = Modifier.weight(1f)) {
                        Text("Проверить (${selected.size})")
                    }
                }
                Text("Проверяются перечисленные узлы, а не работа приложений после входа, доставка сообщений или звонки.",
                    style = MaterialTheme.typography.bodySmall)
            }
        }
        measuredOn?.let { info -> item {
            Text("Замер: ${info.label}", style = MaterialTheme.typography.titleSmall)
            Text(stamp, style = MaterialTheme.typography.labelSmall)
            Text("Контрольный сайт проверяет общую доступность сети, но не заменяет измерение того же узла на другом провайдере.",
                style = MaterialTheme.typography.bodySmall)
        } }
        if (scanning) item {
            LinearProgressIndicator(Modifier.fillMaxWidth())
            Text("Проверка узлов… Готово групп: ${measured.size}")
            TextButton(onClick = { scan?.cancel() }) { Text("Остановить") }
        }
        if (message.isNotBlank()) item { Text(message, color = MaterialTheme.colorScheme.error) }
        if (measured.isNotEmpty()) item {
            if (reference.isEmpty()) OutlinedButton(onClick = {
                reference = measured
                referenceLabel = "${measuredOn?.label.orEmpty()} · $stamp"
            }, enabled = !busy, modifier = Modifier.fillMaxWidth()) { Text("Взять замер для сравнения") }
            else {
                Text("Первый замер: $referenceLabel", style = MaterialTheme.typography.labelSmall)
                Text("Переключите Wi-Fi / мобильную сеть, затем повторите тот же набор узлов.",
                    style = MaterialTheme.typography.bodySmall)
                OutlinedButton(onClick = { start(lastSelection, forComparison = true) }, enabled = !busy,
                    modifier = Modifier.fillMaxWidth()) { Text("Повторить для сравнения") }
            }
            OutlinedButton(onClick = {
                val output = buildString {
                    appendLine(stamp)
                    append(BlockingProbe.report(measuredOn?.label.orEmpty(), measured.flatMap { it.hosts }))
                    if (comparisonRun && reference.isNotEmpty()) {
                        appendLine("Первый замер: $referenceLabel")
                        append(BlockingProbe.report(referenceLabel, reference.flatMap { it.hosts }))
                    }
                    if (traceIp.isNotEmpty()) {
                        appendLine("Маршрут к $traceIp · $traceMode")
                        hops.forEach { appendLine(hopLine(it)) }
                        if (traceNote.isNotEmpty()) appendLine(traceNote)
                    }
                }
                clipboard.setText(AnnotatedString(output))
                message = "Отчёт скопирован."
            }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать отчёт") }
        }
        items(measured, key = { "measurement:${it.title}" }) { service ->
            OutlinedCard(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(service.title, style = MaterialTheme.typography.titleMedium)
                    Text(when (BlockingProbe.serviceStatus(service.hosts)) {
                        ServiceStatus.RESPONDED -> "Узлы ответили"
                        ServiceStatus.PARTIAL -> "Часть проверок не прошла"
                        ServiceStatus.ACCESS_DENIED -> "HTTP ответил, но запрос не обслужен"
                        ServiceStatus.NO_HTTP_RESPONSE -> "HTTP-ответ не получен"
                    })
                    service.hosts.forEach { probe ->
                        HorizontalDivider()
                        Text(probe.target.host, style = MaterialTheme.typography.titleSmall)
                        if (probe.target.label.isNotBlank()) Text(probe.target.label, style = MaterialTheme.typography.labelSmall)
                        Text(summary(BlockingProbe.assess(probe)), style = MaterialTheme.typography.bodySmall)
                        val first = reference.takeIf { comparisonRun }?.firstOrNull { it.title == service.title }?.hosts?.firstOrNull { it.target == probe.target }
                        first?.let { prior -> Text("Первый: ${summary(BlockingProbe.assess(prior))}", style = MaterialTheme.typography.bodySmall) }
                        first?.let { prior -> BlockingProbe.compare(probe, prior) }?.let {
                            Text(it, color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.bodySmall)
                        }
                        Text(stepLine(probe.dns), style = MaterialTheme.typography.bodySmall)
                        if (probe.omitted > 0) Text("Пропущено IP: ${probe.omitted}", style = MaterialTheme.typography.labelSmall)
                        probe.addresses.forEach { address ->
                            Text("${if (address.ipv6) "IPv6" else "IPv4"} · ${address.ip}", style = MaterialTheme.typography.labelMedium)
                            address.steps.forEach { Text(stepLine(it), style = MaterialTheme.typography.bodySmall) }
                            TextButton(onClick = { runTrace(address.ip) }, enabled = !busy,
                                contentPadding = PaddingValues(horizontal = 4.dp)) { Text("Маршрут к IP") }
                            if (traceIp == address.ip) {
                                Text("$traceMode. Молчание узла не означает разрыв HTTPS.", style = MaterialTheme.typography.bodySmall)
                                hops.forEach { Text(hopLine(it), style = MaterialTheme.typography.labelSmall) }
                                if (traceRunning) TextButton(onClick = { trace?.cancel() }) { Text("Остановить трассировку") }
                                if (!traceRunning) hops.lastOrNull { it.address.isNotBlank() }?.let {
                                    Text("Последний ответивший переход: ${it.ttl}. ${it.address}", style = MaterialTheme.typography.bodySmall)
                                }
                                if (traceNote.isNotBlank()) Text(traceNote, style = MaterialTheme.typography.bodySmall)
                            }
                        }
                    }
                }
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

private fun summary(assessment: Assessment) = when (assessment) {
    Assessment.REACHABLE -> "Веб-узел отвечает. Работа после входа не проверена."
    Assessment.HTTP_DENIED -> "Соединение дошло до HTTP. Это может быть авторизация, лимит или политика сервиса."
    Assessment.HTTP_ERROR -> "HTTPS/HTTP дошёл до сервера или шлюза; получена ошибка 5xx."
    Assessment.CERTIFICATE -> "TLS получен, но сертификат не прошёл проверку."
    Assessment.TLS_INTERRUPTED -> "TCP прошёл, TLS не завершился. Возможна фильтрация или сбой TLS; DPI не доказан."
    Assessment.TCP_UNREACHABLE -> "DNS прошёл, TCP не установился. Причина может быть в маршруте, фильтрации или сервере."
    Assessment.DNS_FAILED -> "Сбой DNS. Сравните тот же узел в другой сети."
    Assessment.NO_PUBLIC_IP -> "DNS вернул непубличные IP; приложение к ним не подключалось."
    Assessment.MIXED -> "Разные IP или семейства дали разные результаты."
    Assessment.INCONCLUSIVE -> "Не хватает данных для вывода."
}
