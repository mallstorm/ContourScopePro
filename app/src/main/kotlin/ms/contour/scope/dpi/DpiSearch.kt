package ms.contour.scope.dpi

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.util.concurrent.ConcurrentLinkedQueue

/** Результат проверки одной стратегии. */
data class StrategyScore(
    val line: String,
    val ok: Int,
    val total: Int,
    val avgMs: Long,
    val controlOk: Boolean,
    val full: Boolean,
    val failed: List<String> = emptyList(),
    val note: String = "",
) {
    val rate: Double get() = if (total == 0) 0.0 else ok.toDouble() / total
}

/** Правила ранжирования — отдельно от сети, чтобы проверять тестами. */
object DpiScoring {
    /** Сначала не ломающие контрольные сайты, затем по доле открывшихся, затем полные проверки, затем по скорости. */
    val comparator: Comparator<StrategyScore> =
        compareByDescending<StrategyScore> { it.controlOk }.thenByDescending { it.rate }.thenByDescending { it.full }.thenBy { if (it.avgMs <= 0) Long.MAX_VALUE else it.avgMs }

    fun rank(list: List<StrategyScore>): List<StrategyScore> = list.sortedWith(comparator)

    fun bestForAuto(progress: SearchProgress, network: String, vpnActive: Boolean, scores: List<StrategyScore>): StrategyScore? =
        if (progress.verified && progress.finished && !progress.running && network.isNotEmpty() && progress.network == network && !vpnActive)
            rank(scores).firstOrNull { it.full && it.controlOk && it.ok > 0 } else null

    /** Сайты для проверки: только те, что не открылись без обхода (если заблокированных нет — все). */
    fun targetSites(all: List<String>, baselineFailed: Set<String>): List<String> {
        val blocked = all.filter { it in baselineFailed }
        return if (blocked.isEmpty()) all else blocked
    }

    /** Полное сравнение включает доступные сайты; явные HTTP-отказы не доказывают блокировку. */
    fun comparisonTargets(sites: List<String>, fixedResults: List<DpiProbe.Result>, compareAllSites: Boolean): List<String> {
        val byHost = fixedResults.associateBy { it.host }
        return sites.filter { host ->
            byHost[host]?.let { it.transportFailed || (compareAllSites && it.ok) } == true
        }
    }

    /** Быстрая выборка равномерно по списку, чтобы в неё попали разные сервисы. */
    fun sample(sites: List<String>, n: Int): List<String> {
        if (sites.size <= n) return sites
        return (0 until n).map { sites[(it * sites.size) / n] }
    }
}

data class SearchProgress(
    val running: Boolean = false,
    val phase: String = "",
    val done: Int = 0,
    val total: Int = 0,
    val baselineBlocked: Int = -1,
    val baselineTotal: Int = 0,
    val message: String = "",
    val finished: Boolean = false,
    val verified: Boolean = false,
    val network: String = "",
)

/** Подбор стратегии: базовая проверка без обхода → быстрый прогон всех стратегий параллельно → полная проверка лучших. */
class DpiSearch(private val context: Context) {
    class Config(
        val sites: List<String>,
        val strategies: List<String>,
        val parallel: Int = 4,
        val timeoutSec: Int = 5,
        val finalists: Int = 8,
        val sni: String = "google.com",
        val compareAllSites: Boolean = false,
    )

    private val _progress = MutableStateFlow(SearchProgress())
    val progress: StateFlow<SearchProgress> = _progress.asStateFlow()
    private val _results = MutableStateFlow<List<StrategyScore>>(emptyList())
    val results: StateFlow<List<StrategyScore>> = _results.asStateFlow()

    private fun post(block: (SearchProgress) -> SearchProgress) { _progress.update(block) }

    @Synchronized private fun publish(scores: Collection<StrategyScore>) { _results.value = DpiScoring.rank(scores.toList()) }

    fun prepare() {
        _results.value = emptyList()
        _progress.value = SearchProgress(running = true, phase = "Подготовка", message = "Проверяю сеть и доступность движка.")
    }

    fun finish(message: String) {
        post { it.copy(running = false, finished = true, verified = false, message = message) }
    }

    suspend fun run(config: Config) = coroutineScope {
        prepare()
        // Preserve the archive, but never auto-apply earlier results after a new failed attempt.
        context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).edit().remove("resultsNetwork").apply()
        val network = networkKey(context)
        val blockedByVpn = vpnActive(context)
        if (blockedByVpn) { post { SearchProgress(message = "Выключите VPN: проверка должна идти по обычной сети, иначе результат неверный.", finished = true) }; return@coroutineScope }
        if (!DpiEngine.available(context)) { post { SearchProgress(message = "byedpi недоступен на этом устройстве (нужен arm64).", finished = true) }; return@coroutineScope }
        if (config.sites.isEmpty()) { post { SearchProgress(message = "Выберите сайты для проверки.", finished = true) }; return@coroutineScope }
        if (network.isEmpty()) { post { SearchProgress(message = "Нет активной сети.", finished = true) }; return@coroutineScope }
        fun checkNetwork() {
            if (vpnActive(context) || networkKey(context) != network)
                throw NetworkChanged()
        }
        post { SearchProgress(running = true, phase = "Проверка без обхода", message = "Проверяю доступность и DNS.", network = network) }
        val timeoutMs = config.timeoutSec * 1000
        val engines = ConcurrentLinkedQueue<DpiEngine>()
        var baseMsg = ""
        try {
            // Ordinary DNS baseline first, then a second baseline on fixed addresses.
            // Every candidate uses the SAME address plan as the second baseline.
            val all = (config.sites + DpiSites.control).distinct()
            var engineError = ""
            val base = withContext(Dispatchers.IO) { withEngine(engines, emptyList(), onError = { engineError = it }) { port -> checkAll(all, port, timeoutMs, 8, emptyMap()) } }
            if (base == null) { finish("Не удалось запустить проверочный byedpi: $engineError"); return@coroutineScope }
            checkNetwork()
            val transportFailed = base.filter { it.transportFailed && it.host in config.sites }.map { it.host }
            val httpDenied = base.filter { !it.ok && it.httpReachable && it.host in config.sites }
            if (transportFailed.isEmpty() && !config.compareAllSites) {
                val denied = if (httpDenied.isEmpty()) "" else "\nСервер ответил, но доступ не подтверждён:\n" + httpDenied.take(4).joinToString("\n") { it.host + " — " + it.reason }
                post { it.copy(running = false, finished = true, baselineBlocked = 0, baselineTotal = config.sites.size,
                    message = "Транспортных сбоев не найдено. Подбор DPI не требуется.$denied") }
                return@coroutineScope
            }
            val candidates = ((if (config.compareAllSites) config.sites else transportFailed) + DpiSites.control).distinct()
            post { it.copy(phase = "Проверка DNS", message = "Получаю одинаковые адреса для сравнения стратегий.") }
            // Resolve once, with a bounded shared pool; retain one fixed address across comparisons.
            DpiDns.clear()
            val addresses = withContext(Dispatchers.IO) { resolvePlan(candidates, timeoutMs) }
            val unresolved = candidates.filter { it in config.sites && !addresses.containsKey(it) }
            val resolvedSites = candidates.filter(addresses::containsKey)
            if (resolvedSites.none { it in DpiSites.control }) {
                post { it.copy(running = false, finished = true, message = "DNS: не удалось получить адреса контрольных узлов.") }
                return@coroutineScope
            }
            checkNetwork()
            val fixedBase = withContext(Dispatchers.IO) {
                withEngine(engines, emptyList()) { port -> checkAll(resolvedSites, port, timeoutMs, 8, addresses) }
            }
            if (fixedBase == null) { post { it.copy(running = false, finished = true, message = "Не удалось повторить контрольную проверку.") }; return@coroutineScope }
            checkNetwork()
            val controls = fixedBase.filter { it.host in DpiSites.control }
            if (controls.none { it.ok }) {
                post { it.copy(running = false, finished = true, message = "Контрольные сайты недоступны; сеть или DNS не подтверждены. Результат подбора был бы недостоверным.") }
                return@coroutineScope
            }
            val fixedByHost = fixedBase.associateBy { it.host }
            val dnsRecovered = transportFailed.filter { fixedByHost[it]?.ok == true }
            val targets = DpiScoring.comparisonTargets(if (config.compareAllSites) config.sites else transportFailed, fixedBase, config.compareAllSites)
            val blockedTargets = targets.filter { fixedByHost[it]?.transportFailed == true }
            val why = fixedBase.filter { it.host in blockedTargets }.take(4).joinToString("\n") { it.host + " — " + it.reason }
            val dnsNote = (if (dnsRecovered.isEmpty()) "" else "\nПосле смены DNS/адреса доступны без DPI: " + dnsRecovered.joinToString(", ")) +
                (if (unresolved.isEmpty()) "" else "\nDNS-адрес не получен: " + unresolved.joinToString(", "))
            val httpNote = if (httpDenied.isEmpty()) "" else "\nHTTP-отказы сервера (не доказательство DPI): " + httpDenied.take(4).joinToString(", ") { it.host + " " + it.status }
            baseMsg = "Транспортно недоступно: ${blockedTargets.size}. Узлов для сравнения: ${targets.size}.\n$why$dnsNote$httpNote"
            post { it.copy(baselineBlocked = blockedTargets.size, baselineTotal = config.sites.size, message = baseMsg) }
            if (targets.isEmpty()) {
                post { it.copy(running = false, finished = true, message = "Нет подходящих узлов для сравнения: $baseMsg") }
                return@coroutineScope
            }
            // Only a completed search makes this set eligible for the watchdog.
            val controlHosts = controls.filter { it.ok }.map { it.host }
            // 2. Быстрый прогон: часть заблокированных сайтов + контрольные.
            val quickSites = DpiScoring.sample(targets, 6) + controlHosts.take(1)
            val strategies = config.strategies
            val quick = ConcurrentLinkedQueue<StrategyScore>()
            post { it.copy(phase = "Быстрый прогон", done = 0, total = strategies.size, message = "Стратегий: ${strategies.size}, параллельно: ${config.parallel}\n$baseMsg") }
            val gate = Semaphore(config.parallel.coerceIn(1, 8))
            strategies.map { line ->
                async(Dispatchers.IO) {
                    gate.withPermit {
                        if (!isActive) return@withPermit
                        checkNetwork()
                        val score = evaluate(engines, line, quickSites, targets.toSet(), timeoutMs, config.sni, addresses, full = false)
                        checkNetwork()
                        quick += score
                        post { it.copy(done = it.done + 1) }
                        publish(quick)
                    }
                }
            }.awaitAll()

            // 3. Полная проверка лучших на всех целевых сайтах.
            checkNetwork()
            publish(quick)
            val finalists = DpiScoring.rank(quick.toList()).filter { it.ok > 0 && it.controlOk }.take(config.finalists)
            post { it.copy(phase = "Полная проверка лучших", done = 0, total = finalists.size, message = "Проверяю ${targets.size} сайтов у каждой из ${finalists.size} стратегий\n$baseMsg") }
            val fullResults = ConcurrentLinkedQueue<StrategyScore>()
            finalists.map { f ->
                async(Dispatchers.IO) {
                    gate.withPermit {
                        if (!isActive) return@withPermit
                        checkNetwork()
                        val score = evaluate(engines, f.line, targets + controlHosts, targets.toSet(), timeoutMs, config.sni, addresses, full = true)
                        checkNetwork()
                        fullResults += score
                        post { it.copy(done = it.done + 1) }
                        val merged = quick.filter { q -> fullResults.none { it.line == q.line } } + fullResults
                        publish(merged)
                    }
                }
            }.awaitAll()
            checkNetwork()
            val ranked = DpiScoring.rank(fullResults.toList()) + DpiScoring.rank(quick.filter { q -> fullResults.none { it.line == q.line } })
            _results.value = ranked
            val best = ranked.firstOrNull { it.full && it.controlOk && it.ok > 0 }
            save(ranked, network, targets)
            post { it.copy(running = false, finished = true, verified = best != null, message = if (best == null) "Рабочих стратегий не найдено. Попробуйте полный список или другую сеть." else "Лучшая: ${best.ok} из ${best.total} сайтов") }
            if (best == null) post { it.copy(message = it.message + "\n" + baseMsg) }
        } catch (_: NetworkChanged) {
            _results.value = emptyList()
            post { it.copy(running = false, finished = true, verified = false, message = "Сеть или VPN изменились. Подбор остановлен; начните заново.") }
        } catch (e: CancellationException) {
            _results.value = emptyList()
            post { it.copy(running = false, finished = true, verified = false, message = "Остановлено") }
            throw e
        } catch (e: Exception) {
            _results.value = emptyList()
            post { it.copy(running = false, finished = true, verified = false, message = "Проверка прервана: " + (e.message ?: e.javaClass.simpleName)) }
        } finally {
            engines.forEach { it.stop() }
        }
    }

    private fun checkAll(hosts: List<String>, port: Int, timeoutMs: Int, concurrency: Int, addresses: Map<String, String>): List<DpiProbe.Result> {
        val pool = java.util.concurrent.Executors.newFixedThreadPool(concurrency.coerceAtMost(hosts.size).coerceAtLeast(1))
        try {
            val futures = hosts.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, port, timeoutMs, ip = addresses[h]) } }
            return futures.map { it.get() }
        } finally { pool.shutdownNow() }
    }

    private fun evaluate(engines: ConcurrentLinkedQueue<DpiEngine>, line: String, sites: List<String>, targets: Set<String>, timeoutMs: Int, sni: String, addresses: Map<String, String>, full: Boolean): StrategyScore {
        val args = DpiArgs.build(line, 0, sni).drop(2) // порт подставит withEngine
        val results = withEngine(engines, args) { port -> checkAll(sites, port, timeoutMs, 4, addresses) }
            ?: return StrategyScore(line, 0, targets.size.coerceAtLeast(1), 0, false, full, note = "процесс не запустился")
        val tested = results.filter { it.host in targets }
        val ok = tested.count { it.ok }
        val control = results.filter { it.host in DpiSites.control }
        val controlOk = control.isNotEmpty() && control.all { it.ok }
        val okMs = tested.filter { it.ok }.map { it.ms }
        return StrategyScore(line, ok, tested.size, if (okMs.isEmpty()) 0 else okMs.average().toLong(), controlOk, full, tested.filter { !it.ok }.map { it.host + " — " + it.reason })
    }

    private fun <T> withEngine(engines: ConcurrentLinkedQueue<DpiEngine>, extra: List<String>, onError: (String) -> Unit = {}, block: (Int) -> T): T? {
        val engine = DpiEngine(context)
        engines += engine
        try {
            val port = DpiEngine.freePort()
            val err = engine.start(listOf("-i127.0.0.1", "-p$port") + extra, 2500)
            if (err != null) { onError(err); return null }
            return block(port)
        } finally {
            engine.stop()
            engines -= engine
        }
    }

    private class NetworkChanged : CancellationException("Сеть изменилась")

    private fun resolvePlan(hosts: List<String>, timeoutMs: Int): Map<String, String> {
        val pool = java.util.concurrent.Executors.newFixedThreadPool(6.coerceAtMost(hosts.size).coerceAtLeast(1))
        try {
            return hosts.map { host ->
                pool.submit<Pair<String, String?>> { host to (DpiDns.doh(host, minOf(timeoutMs, 2000)) ?: DpiDns.system(host, minOf(timeoutMs, 3000).toLong())) }
            }.map { it.get() }.mapNotNull { (host, ip) -> ip?.takeUnless { DpiDns.bogus(it) }?.let { host to it } }.toMap()
        } finally { pool.shutdownNow() }
    }

    private fun save(list: List<StrategyScore>, network: String, sites: List<String>) {
        val arr = JSONArray()
        list.take(30).forEach { s ->
            arr.put(JSONObject().put("line", s.line).put("ok", s.ok).put("total", s.total).put("ms", s.avgMs).put("control", s.controlOk).put("full", s.full)
                .put("failed", JSONArray(s.failed)))
        }
        context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).edit().putString("results", arr.toString()).putLong("resultsAt", System.currentTimeMillis())
            .putString("resultsNetwork", network).putString("searchSites", sites.joinToString(" ")).apply()
    }

    companion object {
        fun loadSaved(context: Context): List<StrategyScore> = try {
            val a = JSONArray(context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).getString("results", "[]"))
            (0 until a.length()).map { i ->
                val o = a.getJSONObject(i)
                StrategyScore(o.getString("line"), o.getInt("ok"), o.getInt("total"), o.optLong("ms"), o.optBoolean("control", true), o.optBoolean("full"),
                    o.optJSONArray("failed")?.let { f -> (0 until f.length()).map { f.getString(it) } } ?: emptyList())
            }
        } catch (e: Exception) { emptyList() }

        fun loadSavedForNetwork(context: Context): List<StrategyScore> {
            val prefs = context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE)
            val current = networkKey(context)
            return if (current.isNotEmpty() && current == prefs.getString("resultsNetwork", "") &&
                System.currentTimeMillis() - prefs.getLong("resultsAt", 0L) in 0L..86_400_000L) loadSaved(context) else emptyList()
        }

        fun networkKey(context: Context): String { return try {
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            val n = cm.activeNetwork ?: return ""
            val caps = cm.getNetworkCapabilities(n) ?: return ""
            val links = cm.getLinkProperties(n)
            val transports = listOf(NetworkCapabilities.TRANSPORT_WIFI, NetworkCapabilities.TRANSPORT_CELLULAR, NetworkCapabilities.TRANSPORT_ETHERNET)
                .filter { caps.hasTransport(it) }
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) "" else "${n.networkHandle}:${transports.joinToString(",")}:${links?.interfaceName}:${links?.dnsServers?.joinToString(",") { it.hostAddress.orEmpty() }}"
        } catch (_: Exception) { "" } }

        fun vpnActive(context: Context): Boolean {
            if (ms.contour.scope.vpn.session.VpnSessionManager.state.value.phase.occupies) return true
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            return cm.getNetworkCapabilities(cm.activeNetwork)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true
        }
    }
}
