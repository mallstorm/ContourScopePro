@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package ms.contour.scope.smartdns

import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.provider.Settings
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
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
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import ms.contour.scope.diagnostics.BlockingProbe
import ms.contour.scope.diagnostics.HostProbe
import ms.contour.scope.diagnostics.ProbeTarget
import ms.contour.scope.diagnostics.Service
import ms.contour.scope.diagnostics.ServiceCatalog
import ms.contour.scope.diagnostics.Stage
import ms.contour.scope.diagnostics.Reading
import ms.contour.scope.core.TaskCenter

private data class DnsMeasurement(val service: String, val host: HostProbe, val source: String, val dnsDetail: String)

private val services by lazy {
    ServiceCatalog.all.filter { it.group == "ИИ" }
}

@Composable
internal fun SmartDnsScreen() {
    val ctx = LocalContext.current
    val routes by ms.contour.scope.uce.AppRouteService.state.collectAsState()
    val manager = remember(ctx) { ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager }
    val clipboard = LocalClipboardManager.current
    val scope = rememberCoroutineScope()
    val prefs = remember(ctx) { ctx.getSharedPreferences("smart-dns", Context.MODE_PRIVATE) }
    var catalog by remember { mutableStateOf<DnsCatalog?>(null) }
    var profileId by rememberSaveable { mutableStateOf(prefs.getString("id", "").orEmpty()) }
    var customDoh by rememberSaveable { mutableStateOf(prefs.getString("doh", "").orEmpty()) }
    var customDot by rememberSaveable { mutableStateOf(prefs.getString("dot", "").orEmpty()) }
    var customTarget by rememberSaveable { mutableStateOf("") }
    var selected by rememberSaveable { mutableStateOf(ArrayList(services.map { it.title })) }
    var privateDns by remember { mutableStateOf("") }
    var preferDot by rememberSaveable { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var action by remember { mutableStateOf<TaskCenter.Tracked?>(null) }
    var message by remember { mutableStateOf("") }
    var providerStatus by remember { mutableStateOf("") }
    var results by remember { mutableStateOf(emptyList<DnsMeasurement>()) }
    var section by rememberSaveable { mutableIntStateOf(0) }
    var comparison by remember { mutableStateOf(emptyList<DnsMatrixRow>()) }
    var comparisonTotal by remember { mutableIntStateOf(0) }
    var healthTotal by remember { mutableIntStateOf(0) }
    var healthDone by remember { mutableIntStateOf(0) }

    fun checkActive() {
        val link = manager.activeNetwork?.let { manager.getLinkProperties(it) }
        privateDns = when {
            link?.isPrivateDnsActive != true -> "Private DNS не активен на текущей сети"
            link.privateDnsServerName.isNullOrBlank() -> "Private DNS активен в автоматическом режиме"
            else -> "Активный Private DNS: ${link.privateDnsServerName}"
        }
    }
    val lifecycle = androidx.lifecycle.compose.LocalLifecycleOwner.current
    DisposableEffect(lifecycle) {
        val observer = androidx.lifecycle.LifecycleEventObserver { _, event ->
            if (event == androidx.lifecycle.Lifecycle.Event.ON_RESUME) checkActive()
        }
        lifecycle.lifecycle.addObserver(observer)
        onDispose { lifecycle.lifecycle.removeObserver(observer) }
    }
    LaunchedEffect(Unit) {
        catalog = withContext(Dispatchers.IO) { runCatching { SmartDnsClient.offline(ctx) }.getOrNull() }
        if (profileId.isBlank()) profileId = catalog?.providers?.firstOrNull()?.id.orEmpty()
        if (catalog == null) message = "Не удалось прочитать локальный реестр."
        checkActive()
        val active = manager.activeNetwork
        if (active != null && manager.getNetworkCapabilities(active)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == false &&
            (!prefs.getBoolean("remote_only_initialized", false) ||
                System.currentTimeMillis() - prefs.getLong("last_refresh", 0L) >= 86_400_000L)) {
            busy = true
            try {
                val fresh = withContext(Dispatchers.IO) { SmartDnsClient.refresh(ctx, active) }
                catalog = fresh
                prefs.edit().putBoolean("remote_only_initialized", true).putLong("last_refresh", System.currentTimeMillis()).apply()
                message = ""
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { if (catalog?.diagnostics.isNullOrEmpty()) message = "Каталог GitHub недоступен. Попробуйте обновить на вкладке DNS." }
            finally { busy = false }
        }
    }
    val chosen = catalog?.providers?.firstOrNull { it.id == profileId }
    val manualDoh = SmartDnsClient.doh(customDoh)
    val manualDot = SmartDnsClient.dot(customDot)
    val profile = if (profileId == "manual:input") {
        if (manualDoh != null || manualDot != null) DnsProfile("manual:input", "Свой профиль", manualDoh, manualDot) else null
    } else chosen
    val entry = ProbeTarget.parse(customTarget)?.takeIf { it.secure }
    fun directNetwork(): Network? {
        val active = manager.activeNetwork
        if (active == null) message = "Нет активного подключения."
        else if (manager.getNetworkCapabilities(active)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) != false) {
            message = "Для замера без VPN отключите активный VPN и повторите."
            return null
        }
        return active
    }

    fun test(system: Boolean) {
        val net = directNetwork() ?: return
        val resolver = profile?.let { if (preferDot && it.dot != null) it.copy(doh = null) else it }
        if (!system && resolver == null) return
        val chosenTargets = services.filter { it.title in selected } +
            listOfNotNull(entry?.let { Service("Свой домен", "ИИ", listOf(it)) })
        if (chosenTargets.isEmpty() || (customTarget.isNotBlank() && entry == null)) return
        prefs.edit().putString("id", profileId).putString("doh", manualDoh.orEmpty()).putString("dot", manualDot.orEmpty()).apply()
        checkActive()
        providerStatus = ""
        results = emptyList()
        comparison = emptyList()
        comparisonTotal = 0
        busy = true
        message = ""
        val source = if (system) privateDns else "${resolver?.name} · ${if (resolver?.doh != null) "DoH" else "DoT"} · тест Контура"
        action = TaskCenter.launchTracked(scope,TaskCenter.Kind.DNS_CHECK,"Проверка Smart DNS",if(system)"Системный DNS" else "Выбранный DNS") { task ->
            try {
                val total = chosenTargets.sumOf { it.targets.size }
                if (!system) {
                    providerStatus = "$source · проверяю DNS-провайдера…"
                    val started = android.os.SystemClock.elapsedRealtime()
                    val check = withContext(Dispatchers.IO) { SmartDnsClient.preflight(net, requireNotNull(resolver)) }
                    if (manager.activeNetwork != net) {
                        providerStatus = ""
                        message = "Сеть сменилась. Повторите замер."
                        task.failed("Сеть сменилась")
                        return@launchTracked
                    }
                    val elapsed = android.os.SystemClock.elapsedRealtime() - started
                    providerStatus = "$source · ${check.detail} · $elapsed мс"
                    if (!check.ok) {
                        message = "Сервисы не проверялись: контрольный DNS-запрос не прошёл."
                        task.failed("Контроль DNS не прошёл")
                        return@launchTracked
                    }
                    providerStatus += " · проверяю сервисы"
                }
                coroutineScope {
                    val gate = Semaphore(4)
                    chosenTargets.flatMap { svc -> svc.targets.map { t ->
                        async {
                            val result = withContext(Dispatchers.IO) {
                                gate.withPermit {
                                    val job = currentCoroutineContext().job
                                    var detail = ""
                                    val probe = BlockingProbe.probe(t, { host ->
                                        if (system) net.getAllByName(host).toList()
                                        else SmartDnsClient.resolve(net, requireNotNull(resolver), host).let { detail = it.details; it.ips }
                                    }, { net.socketFactory.createSocket() }, {
                                        job.ensureActive()
                                        if (manager.activeNetwork != net) throw CancellationException("Сеть сменилась")
                                    })
                                    DnsMeasurement(svc.title, probe, source, detail)
                                }
                            }
                            results = results + result
                            task.progress(if(total>0) results.size.toFloat()/total else -1f,"Проверено ${results.size} из $total")
                        }
                    } }.awaitAll()
                }
                providerStatus = providerStatus.removeSuffix(" · проверяю сервисы")
                if (manager.activeNetwork != net) { message = "Сеть сменилась. Повторите замер."; task.failed("Сеть сменилась") }
                else task.done("Проверено ${results.size} целей")
            } catch (e: CancellationException) {
                providerStatus = if (providerStatus.endsWith("…")) "" else providerStatus.removeSuffix(" · проверяю сервисы")
                message = "Проверка остановлена. Показаны завершённые замеры."
                throw e
            } catch (_: Exception) { message = "Проверка прервалась."; task.failed("Проверка прервана") }
            finally { busy = false }
        }
    }

    fun compareAll() {
        val net = directNetwork() ?: return
        val chosenTargets = services.filter { it.title in selected } +
            listOfNotNull(entry?.let { Service("Свой домен", "ИИ", listOf(it)) })
        val profiles = (catalog?.providers.orEmpty() + listOfNotNull(profile?.takeIf { it.id == "manual:input" })).distinctBy { it.id }
        val attempts = SmartDnsMatrix.attempts(profiles)
        if (attempts.isEmpty() || chosenTargets.isEmpty() || (customTarget.isNotBlank() && entry == null)) return
        busy = true; comparison = emptyList(); comparisonTotal = attempts.size; results = emptyList()
        providerStatus = ""; message = "Проверяю DNS, TLS и публичные HTTPS-ответы."
        action = TaskCenter.launchTracked(scope,TaskCenter.Kind.DNS_CHECK,"Сравнение Smart DNS","Подключений: ${attempts.size}") { task ->
            try {
                SmartDnsMatrix.run(ctx, net, attempts, chosenTargets, {
                    manager.activeNetwork == net &&
                        manager.getNetworkCapabilities(net)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == false
                }) { row -> comparison = SmartDnsMatrix.rank(comparison + row);task.progress(comparison.size.toFloat()/comparisonTotal,"Проверено ${comparison.size} из $comparisonTotal") }
                message = "Проверено ${comparison.size} из $comparisonTotal подключений. Вход в аккаунт не проверялся."
                task.done("Проверено ${comparison.size} подключений")
            } catch (e: CancellationException) {
                message = "Подбор остановлен или сеть изменилась. Показаны завершённые замеры."
                throw e
            } catch (e: Exception) {
                message = "Подбор прерван: " + (e.message ?: e.javaClass.simpleName);task.failed("Подбор прерван")
            } finally { busy = false }
        }
    }

    fun checkCatalog() {
        val net = directNetwork() ?: return
        val active = catalog?.providers.orEmpty()
        if (active.isEmpty()) { message = "Отметьте хотя бы один DNS для проверки."; return }
        busy = true; message = "Проверяю доступность DNS-провайдеров."; healthTotal = active.size; healthDone = 0; comparisonTotal = 0
        action = TaskCenter.launchTracked(scope,TaskCenter.Kind.DNS_CHECK,"Проверка каталога DNS","Провайдеров: ${active.size}") { task ->
            try {
                val unchanged = {
                    manager.activeNetwork == net && manager.getNetworkCapabilities(net)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == false
                }
                val (rows, controlOk) = DnsAvailability.scan(net, active, unchanged) { healthDone++;task.progress(if(healthTotal>0)healthDone.toFloat()/healthTotal else -1f,"Проверено $healthDone из $healthTotal") }
                if (!unchanged()) throw CancellationException("Сеть сменилась")
                val disabled = DnsAvailability.record(ctx, rows, controlOk)
                catalog = SmartDnsClient.offline(ctx)
                message = if (controlOk) "Проверено ${rows.size}; отключено ${disabled.size}. Снятые отметки сохраняются до ручного включения."
                    else "Контроль сети не прошёл. Ни один провайдер не отключён."
                if (profileId in disabled) { profileId = ""; prefs.edit().remove("id").apply() }
                if(controlOk) task.done("Проверено ${rows.size}") else task.failed("Контроль сети не прошёл")
            } catch (e: CancellationException) {
                message = "Проверка отменена или сеть сменилась. Отметки не изменены."
                throw e
            } catch (_: Exception) { message = "Проверка прервана. Отметки не изменены.";task.failed("Проверка прервана") }
            finally { busy = false; healthTotal = 0 }
        }
    }

    fun selectProvider(id: String, dot: Boolean = false) {
        profileId = id; preferDot = dot
        prefs.edit().putString("id", id).apply()
    }

    Column(Modifier.fillMaxSize()) {
        Surface(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
            color = MaterialTheme.colorScheme.surfaceContainerHigh, shape = RoundedCornerShape(18.dp)) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Text("Smart DNS", style = MaterialTheme.typography.headlineSmall)
                Text("Выбрано для проверки: " + (profile?.name ?: "не выбрано"), style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.primary)
                Text("Выбор здесь не меняет системный DNS и не включает карточку маршрутизации.", style = MaterialTheme.typography.bodySmall)
                Text(privateDns, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (busy) {
                    if (healthTotal > 0) {
                        LinearProgressIndicator(progress = { healthDone.toFloat() / healthTotal }, modifier = Modifier.fillMaxWidth())
                        Text("DNS: $healthDone / $healthTotal", style = MaterialTheme.typography.labelMedium)
                    } else if (comparisonTotal > 0) {
                        LinearProgressIndicator(progress = { comparison.size.toFloat() / comparisonTotal }, modifier = Modifier.fillMaxWidth())
                        Text("Проверено ${comparison.size} / $comparisonTotal", style = MaterialTheme.typography.labelMedium)
                    } else LinearProgressIndicator(Modifier.fillMaxWidth())
                    TextButton(onClick = { action?.cancel() }) { Text("Остановить") }
                }
            }
        }
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            listOf("Подбор", "DNS", "Подключение").forEachIndexed { i, title ->
                FilterChip(section == i, { section = i }, label = { Text(title, maxLines = 1) }, modifier = Modifier.weight(1f))
            }
        }
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            if (section == 0) {
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(7.dp)) {
                            Text("Сервисы", style = MaterialTheme.typography.titleMedium)
                            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                services.forEach { svc ->
                                    FilterChip(svc.title in selected, {
                                        selected = ArrayList(if (svc.title in selected) selected - svc.title else selected + svc.title)
                                    }, label = { Text(svc.title) }, enabled = !busy)
                                }
                            }
                            OutlinedTextField(customTarget, { customTarget = it.take(300) }, Modifier.fillMaxWidth(),
                                label = { Text("Дополнительный домен") }, singleLine = true, enabled = !busy,
                                isError = customTarget.isNotBlank() && entry == null)
                            Button(onClick = { compareAll() }, modifier = Modifier.fillMaxWidth(),
                                enabled = !busy && catalog != null && (selected.isNotEmpty() || entry != null) && (customTarget.isBlank() || entry != null)) {
                                Text("Подобрать лучший DNS")
                            }
                            OutlinedButton(onClick = { test(false) }, modifier = Modifier.fillMaxWidth(),
                                enabled = !busy && profile != null && (selected.isNotEmpty() || entry != null) && (customTarget.isBlank() || entry != null)) {
                                Text("Проверить выбранный DNS")
                            }
                            if (profile?.doh != null && profile.dot != null) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    Checkbox(preferDot, { preferDot = it }, enabled = !busy)
                                    Text("Одиночный тест через DoT")
                                }
                            }
                            Text("Подбор проверяет отмеченные DNS: DoH, DoT и документированные DoQ (только диагностика). Отключите VPN на время прямого замера.",
                                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                }
                if (message.isNotBlank()) item { Text(message, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary) }
                if (providerStatus.isNotBlank()) item {
                    OutlinedCard(Modifier.fillMaxWidth()) { Column(Modifier.padding(12.dp)) { Text("Диагностика DNS", style = MaterialTheme.typography.titleMedium); Text(providerStatus) } }
                }
                if (comparison.isNotEmpty()) item {
                    Text("Рейтинг DNS · ${comparison.size} / $comparisonTotal", style = MaterialTheme.typography.titleMedium)
                    Text("Сначала успешные HTTPS-ответы, затем доступность и задержка DNS. HTTP 401/403 и редиректы не доказывают доступ к аккаунту.",
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                items(comparison, key = { it.attempt.key }) { row ->
                    DnsComparisonCard(row, enabled = !busy, selected = profileId == row.attempt.original.id,
                        onSelect = { selectProvider(row.attempt.original.id, row.attempt.transport == "DoT") })
                }
                val groups = results.groupBy { it.service }
                if (groups.isNotEmpty()) item {
                    Text("Результаты · ${results.first().source}", style = MaterialTheme.typography.titleMedium)
                    Text("403 — ответ получен, доступ не подтверждён. 3xx — переадресация не проверялась.", style = MaterialTheme.typography.bodySmall)
                }
                items(groups.keys.toList(), key = { "result:$it" }) { title ->
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                            Text(title, style = MaterialTheme.typography.titleMedium)
                            groups.getValue(title).forEach { result ->
                                val probe = result.host
                                Text(probe.target.host, style = MaterialTheme.typography.titleSmall)
                                Text("DNS: ${if (probe.dns.reading == Reading.OK) probe.dns.detail else "нет доступного IP"} · ${probe.dns.ms} мс")
                                if (result.dnsDetail.isNotBlank()) Text(result.dnsDetail, style = MaterialTheme.typography.labelSmall)
                                probe.addresses.forEach { addr ->
                                    val end = addr.steps.lastOrNull()
                                    val status = when {
                                        end?.http != null -> "HTTP ${end.http}"
                                        end != null -> "${end.stage}: ${when (end.reading) {
                                            Reading.TIMEOUT -> "тайм-аут"
                                            Reading.NO_ROUTE -> "нет маршрута"
                                            Reading.REFUSED -> "отклонено"
                                            Reading.RESET -> "сброс"
                                            Reading.TLS_CERTIFICATE -> "ошибка сертификата"
                                            else -> "не прошёл"
                                        }}"
                                        else -> "не проверен"
                                    }
                                    Text("${addr.ip} · $status${if (end?.stage == Stage.HTTP) " · ${end.ms} мс" else ""}")
                                }
                            }
                        }
                    }
                }
        
            } else if (section == 1) {
                item {
                    Text("Каталог DNS", style = MaterialTheme.typography.titleMedium)
                    catalog?.let { Text("${it.source} · ${it.renewed} · ${it.providers.size} для выбора / ${it.diagnostics.size} для теста", style = MaterialTheme.typography.bodySmall) }
                    OutlinedButton(onClick = {
                        val net = directNetwork() ?: return@OutlinedButton
                        busy = true; message = ""; comparisonTotal = 0
                        action = TaskCenter.launchTracked(scope,TaskCenter.Kind.DNS_CHECK,"Обновление каталога DNS") { task ->
                            try {
                                catalog = withContext(Dispatchers.IO) { SmartDnsClient.refresh(ctx, net) }
                                prefs.edit().putBoolean("remote_only_initialized", true).putLong("last_refresh", System.currentTimeMillis()).apply()
                                message = "Каталог обновлён.";task.done("Каталог обновлён")
                            } catch (e: CancellationException) { throw e }
                            catch (_: Exception) { message = "Каталог недоступен. Оставлена последняя проверенная копия.";task.failed("Каталог недоступен") }
                            finally { busy = false }
                        }
                    }, enabled = !busy, modifier = Modifier.fillMaxWidth()) { Text("Обновить из GitHub") }
                    Button(onClick = { checkCatalog() }, enabled = !busy && catalog?.providers?.isNotEmpty() == true,
                        modifier = Modifier.fillMaxWidth()) { Text("Проверить отмеченные") }
                    Text("Галка — участвует в подборе и доступен для выбора. Дважды не ответивший DNS отключается только при успешном контроле сети. Вернуть его можно вручную. Действующий маршрут автоматически не заменяется.", style = MaterialTheme.typography.bodySmall)
                    if (message.isNotBlank()) Text(message, style = MaterialTheme.typography.bodySmall)
                }
                items(catalog?.diagnostics.orEmpty(), key = { it.id }) { row ->
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Checkbox(!row.diagnosticOnly, { checked ->
                                    DnsAvailability.setEnabled(ctx, row.id, checked)
                                    catalog = SmartDnsClient.offline(ctx)
                                    if (!checked && profileId == row.id) { profileId = ""; prefs.edit().remove("id").apply() }
                                }, enabled = !busy)
                                Column(Modifier.weight(1f)) {
                                    Text(row.name, style = MaterialTheme.typography.titleSmall)
                                    Text(listOfNotNull(row.doh?.let { "DoH" }, row.dot?.let { "DoT" }, row.doq?.let { "DoQ (тест)" }).joinToString(" · ") +
                                        if (row.diagnosticOnly) " · Выключен" else " · Включён",
                                        style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                                }
                            }
                            row.notice?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
                            DnsAvailability.note(ctx, row.id).takeIf { it.isNotBlank() }?.let {
                                Text(it, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                            if (!row.diagnosticOnly) TextButton(onClick = { selectProvider(row.id) }, enabled = !busy) {
                                Text(if (profileId == row.id) "Выбран" else "Выбрать для проверки")
                            }
                        }
                    }
                }
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                RadioButton(profileId == "manual:input", { selectProvider("manual:input") }, enabled = !busy)
                                Text("Свой DNS", style = MaterialTheme.typography.titleMedium)
                            }
                            if (profileId == "manual:input") {
                                OutlinedTextField(customDoh, { customDoh = it.take(300) }, Modifier.fillMaxWidth(), label = { Text("DoH URL") },
                                    enabled = !busy, singleLine = true, isError = customDoh.isNotBlank() && manualDoh == null)
                                OutlinedTextField(customDot, { customDot = it.take(265) }, Modifier.fillMaxWidth(), label = { Text("Хост DoT") },
                                    enabled = !busy, singleLine = true, isError = customDot.isNotBlank() && manualDot == null)
                            }
                        }
                    }
                }
            } else {
                if (routes.phase == ms.contour.scope.uce.AppRoutesPhase.ON && !routes.applying && routes.dnsTraffic.isNotEmpty()) item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text("Активные Smart DNS · карточки", style = MaterialTheme.typography.titleMedium)
                            routes.dnsTraffic.toSortedMap().forEach { (id, traffic) ->
                                Text("${catalog?.providers?.firstOrNull { it.id == id }?.name ?: id}: ${traffic.label()}" +
                                    if (traffic.active) " · передача" else "", style = MaterialTheme.typography.bodyMedium)
                            }
                            Text("Байты соединений DoH, включая TLS; не объём скачанных видео и сайтов.", style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
                item {
                    OutlinedCard(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(7.dp)) {
                            Text("Без удалённого VPN", style = MaterialTheme.typography.titleMedium)
                            Text("Android Private DNS работает для всего устройства. Для отдельного приложения используй карточку маршрутизации → Smart DNS: локальный VPN направляет трафик напрямую, DNS — через выбранный сервис.")
                            Text(privateDns, color = MaterialTheme.colorScheme.primary)
                            Text("Системный Private DNS: Android не предоставляет раздельные счётчики стороннему приложению.", style = MaterialTheme.typography.bodySmall)
                            profile?.dot?.let { host ->
                                Text(host, style = MaterialTheme.typography.bodyMedium)
                                OutlinedButton({ clipboard.setText(AnnotatedString(host)); message = "Имя DoT скопировано." }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать имя для Android") }
                            }
                            profile?.doh?.let { url ->
                                OutlinedButton({ clipboard.setText(AnnotatedString(url)); message = "DoH скопирован." }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать DoH для браузера") }
                            }
                            Button(onClick = {
                                runCatching { ctx.startActivity(Intent(Settings.ACTION_WIRELESS_SETTINGS)) }
                                    .onFailure { message = "Откройте Настройки → Сеть → Частный DNS." }
                            }, modifier = Modifier.fillMaxWidth()) { Text("Открыть настройки Android") }
                            OutlinedButton(onClick = { section = 0; test(true) }, enabled = !busy && (selected.isNotEmpty() || entry != null) && (customTarget.isBlank() || entry != null),
                                modifier = Modifier.fillMaxWidth()) { Text("Проверить активный Private DNS") }
                            if (message.isNotBlank()) Text(message, style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun DnsComparisonCard(row: DnsMatrixRow, enabled: Boolean, selected: Boolean, onSelect: () -> Unit) {
    val profile = row.attempt.original
    var details by remember(row.attempt.key) { mutableStateOf(false) }
    OutlinedCard(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(profile.name, style = MaterialTheme.typography.titleMedium)
                    Text(row.attempt.transport + if (profile.diagnosticOnly || row.attempt.transport == "DoQ") " · Диагностика" else "", style = MaterialTheme.typography.labelMedium)
                }
                Text(if (row.controlOk) "${row.reachable}/${row.expected}" else "Нет ответа",
                    color = if (row.controlOk && row.reachable > 0) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.error,
                    style = MaterialTheme.typography.titleMedium)
            }
            Text(if (row.controlOk) "DNS ${row.dnsCount}/${row.expected} · HTTP ${row.responded}/${row.expected} · " +
                (if (row.dnsMedian == Long.MAX_VALUE) "—" else "${row.dnsMedian} мс DNS") else row.preflight,
                style = MaterialTheme.typography.bodySmall)
            if (row.controlOk) FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                row.hosts.groupBy { it.service }.forEach { (service, hosts) ->
                    val ok = hosts.count { it.ok }
                    Surface(shape = RoundedCornerShape(8.dp), color = if (ok > 0) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
                        Text("$service $ok/${hosts.size}", Modifier.padding(horizontal = 8.dp, vertical = 5.dp), style = MaterialTheme.typography.labelSmall)
                    }
                }
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                if (!profile.diagnosticOnly && row.controlOk && row.attempt.transport != "DoQ") TextButton(onSelect, enabled = enabled) { Text(if (selected) "Выбран" else "Выбрать DNS") }
                if (row.hosts.isNotEmpty()) TextButton({ details = !details }) { Text(if (details) "Свернуть" else "Подробнее") }
            }
            if (details) row.hosts.forEach { host ->
                Text("${host.probe.target.host} · ${if (host.codes.isEmpty()) "нет HTTP" else host.codes.joinToString("/")}", style = MaterialTheme.typography.bodySmall)
                Text(host.dnsDetail, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}
