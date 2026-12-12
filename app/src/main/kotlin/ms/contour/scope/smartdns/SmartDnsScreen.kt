package ms.contour.scope.smartdns

import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.provider.Settings
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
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

private data class DnsMeasurement(val service: String, val host: HostProbe, val source: String, val dnsDetail: String)

private val services by lazy {
    ServiceCatalog.all.filter { it.group == "ИИ" } + listOf(
        service("Grok", "grok.com", "api.x.ai"),
        service("Copilot", "copilot.microsoft.com", "api.githubcopilot.com"),
        service("Google AI Studio", "aistudio.google.com", "accounts.google.com"),
    )
}
private fun service(title: String, vararg names: String) = Service(title, "ИИ", names.map { requireNotNull(ProbeTarget.parse(it)) })

@Composable
internal fun SmartDnsScreen() {
    val ctx = LocalContext.current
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
    var action by remember { mutableStateOf<Job?>(null) }
    var message by remember { mutableStateOf("") }
    var providerStatus by remember { mutableStateOf("") }
    var results by remember { mutableStateOf(emptyList<DnsMeasurement>()) }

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
        if (catalog == null) message = "Не удалось прочитать локальный реестр."
        checkActive()
        val active = manager.activeNetwork
        if (active != null && manager.getNetworkCapabilities(active)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == false &&
            System.currentTimeMillis() - prefs.getLong("last_refresh", 0L) >= 86_400_000L) {
            busy = true
            try {
                val fresh = withContext(Dispatchers.IO) { SmartDnsClient.refresh(ctx, active) }
                catalog = fresh
                prefs.edit().putLong("last_refresh", System.currentTimeMillis()).apply()
                message = ""
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { if (catalog == null) message = "Не удалось загрузить реестр." }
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
        busy = true
        message = ""
        val source = if (system) privateDns else "${resolver?.name} · ${if (resolver?.doh != null) "DoH" else "DoT"} · тест Контура"
        action = scope.launch {
            try {
                if (!system) {
                    providerStatus = "$source · проверяю DNS-провайдера…"
                    val started = android.os.SystemClock.elapsedRealtime()
                    val check = withContext(Dispatchers.IO) { SmartDnsClient.preflight(net, requireNotNull(resolver)) }
                    if (manager.activeNetwork != net) {
                        providerStatus = ""
                        message = "Сеть сменилась. Повторите замер."
                        return@launch
                    }
                    val elapsed = android.os.SystemClock.elapsedRealtime() - started
                    providerStatus = "$source · ${check.detail} · $elapsed мс"
                    if (!check.ok) {
                        message = "Сервисы не проверялись: контрольный DNS-запрос не прошёл."
                        return@launch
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
                        }
                    } }.awaitAll()
                }
                providerStatus = providerStatus.removeSuffix(" · проверяю сервисы")
                if (manager.activeNetwork != net) message = "Сеть сменилась. Повторите замер."
            } catch (e: CancellationException) {
                providerStatus = if (providerStatus.endsWith("…")) "" else providerStatus.removeSuffix(" · проверяю сервисы")
                message = "Проверка остановлена. Показаны завершённые замеры."
                throw e
            } catch (_: Exception) { message = "Проверка прервалась." }
            finally { busy = false }
        }
    }

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        item {
            Text("Smart DNS", style = MaterialTheme.typography.titleLarge)
            Text("Без VPN. Выбор сервиса определяет, какие адреса проверяет Контур, а не какие приложения перенастраивает Android.")
        }
        item {
            Text("Провайдеры", style = MaterialTheme.typography.titleMedium)
            if (busy && results.isEmpty()) Text("Загрузка или проверка…", style = MaterialTheme.typography.labelSmall)
            catalog?.let { Text("${it.source} · ${it.renewed} · ${it.providers.size} проф.") }
            OutlinedButton(onClick = {
                val net = directNetwork() ?: return@OutlinedButton
                busy = true; message = ""
                action = scope.launch {
                    try {
                        catalog = withContext(Dispatchers.IO) { SmartDnsClient.refresh(ctx, net) }
                        prefs.edit().putLong("last_refresh", System.currentTimeMillis()).apply()
                        message = "Каталог обновлён."
                    } catch (e: CancellationException) { throw e }
                    catch (_: Exception) { message = "GitHub не ответил или реестр не прошёл проверку. Оставлена последняя копия." }
                    finally { busy = false }
                }
            }, enabled = !busy, modifier = Modifier.fillMaxWidth()) { Text("Обновить список с GitHub") }
        }
        items(catalog?.providers.orEmpty(), key = { it.id }) { row ->
            Row(verticalAlignment = Alignment.CenterVertically) {
                RadioButton(profileId == row.id, {
                    profileId = row.id
                    prefs.edit().putString("id", row.id).apply()
                }, enabled = !busy)
                Column {
                    Text(row.name, style = MaterialTheme.typography.titleSmall)
                    Text(listOfNotNull(row.doh?.let { "DoH" }, row.dot?.let { "Private DNS / DoT" }).joinToString(" · "),
                        style = MaterialTheme.typography.labelSmall)
                }
            }
        }
        item {
            Row(verticalAlignment = Alignment.CenterVertically) {
                RadioButton(profileId == "manual:input", { profileId = "manual:input" }, enabled = !busy)
                Text("Свой провайдер")
            }
            if (profileId == "manual:input") {
                OutlinedTextField(customDoh, { customDoh = it.take(300) }, Modifier.fillMaxWidth(), label = { Text("DoH URL (необязательно)") },
                    enabled = !busy, singleLine = true, isError = customDoh.isNotBlank() && manualDoh == null)
                OutlinedTextField(customDot, { customDot = it.take(265) }, Modifier.fillMaxWidth(), label = { Text("Имя хоста DoT (необязательно)") },
                    enabled = !busy, singleLine = true, isError = customDot.isNotBlank() && manualDot == null)
            }
        }
        item {
            HorizontalDivider()
            Text("Что проверить", style = MaterialTheme.typography.titleMedium)
            services.forEach { s ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(s.title in selected, { check ->
                        selected = ArrayList(if (check) selected + s.title else selected - s.title)
                    }, enabled = !busy)
                    Text(s.title)
                }
            }
            OutlinedTextField(customTarget, { customTarget = it.take(300) }, Modifier.fillMaxWidth(),
                label = { Text("Свой домен (необязательно)") }, singleLine = true, enabled = !busy,
                isError = customTarget.isNotBlank() && entry == null)
            profile?.notice?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            if (profile?.doh != null && profile.dot != null) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(preferDot, { preferDot = it }, enabled = !busy)
                    Text("Проверить DoT для Private DNS (иначе DoH)")
                }
            }
            Button(onClick = { test(false) }, enabled = !busy && profile != null && (selected.isNotEmpty() || entry != null) &&
                (customTarget.isBlank() || entry != null), modifier = Modifier.fillMaxWidth()) { Text("Проверить выбранный DNS") }
            Text("Тест отправит выбранные домены DNS-провайдеру и проверит HTTPS у полученных IP. Не проверяет аккаунт, чат или API с ключом.",
                style = MaterialTheme.typography.bodySmall)
        }
        item {
            HorizontalDivider()
            Text("Подключение без VPN", style = MaterialTheme.typography.titleMedium)
            Text(privateDns)
            if (profile?.dot != null) {
                Text("Имя хоста: ${profile.dot}. Android применяет Private DNS глобально, а не к выбранным приложениям.")
                OutlinedButton(onClick = {
                    clipboard.setText(AnnotatedString(profile.dot))
                    message = "Имя DoT скопировано."
                }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать имя для Android") }
            } else {
                Text("Ссылка DoH подходит для проверки и браузеров с собственным DNS. Для системного Private DNS нужно подтверждённое имя DoT, не URL.")
                profile?.doh?.let { url ->
                    OutlinedButton(onClick = {
                        clipboard.setText(AnnotatedString(url))
                        message = "DoH-ссылка скопирована для настройки браузера."
                    }, modifier = Modifier.fillMaxWidth()) { Text("Скопировать DoH для браузера") }
                }
            }
            OutlinedButton(onClick = {
                runCatching { ctx.startActivity(Intent(Settings.ACTION_WIRELESS_SETTINGS)) }
                    .onFailure { message = "Откройте вручную: Настройки Android → Сеть → Частный DNS." }
            }, modifier = Modifier.fillMaxWidth()) { Text("Открыть настройки сети Android") }
            OutlinedButton(onClick = { test(true) }, enabled = !busy && (selected.isNotEmpty() || entry != null) &&
                (customTarget.isBlank() || entry != null), modifier = Modifier.fillMaxWidth()) { Text("Проверить DNS, активный в Android") }
        }
        if (busy) item {
            LinearProgressIndicator(Modifier.fillMaxWidth())
            TextButton(onClick = { action?.cancel() }) { Text("Остановить") }
        }
        if (providerStatus.isNotBlank()) item {
            OutlinedCard(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp)) {
                    Text("DNS-провайдер", style = MaterialTheme.typography.titleMedium)
                    Text(providerStatus)
                }
            }
        }
        if (message.isNotBlank()) item { Text(message) }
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
    }
}
