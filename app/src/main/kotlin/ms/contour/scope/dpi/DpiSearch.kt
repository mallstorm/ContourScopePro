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
import ms.contour.scope.vpn.session.VpnSessionManager
import ms.contour.scope.vpn.session.VpnPhase
import ms.contour.scope.vpn.session.VpnSlot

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
    // Older archived rows intentionally default to false: they did not prove
    // repeated named-path website/CDN evidence.
    val qualified: Boolean = false,
    val rounds: Int = 0,
    val websiteOk: Boolean = false,
    val mediaOk: Boolean = false,
    val controlUncertain: Boolean = false,
    val targetChecked: Int = total,
    val apiOk: Boolean = false,
    val worstRate: Double = 0.0,
) {
    val rate: Double get() = if (total == 0) 0.0 else ok.toDouble() / total
}

/** Правила ранжирования — отдельно от сети, чтобы проверять тестами. */
object DpiScoring {
    /** Сначала не ломающие контрольные сайты, затем по доле открывшихся, затем полные проверки, затем по скорости. */
    val comparator: Comparator<StrategyScore> =
        compareByDescending<StrategyScore> { it.qualified }.thenByDescending { it.controlOk }.thenByDescending { it.websiteOk && it.mediaOk && it.apiOk }.thenByDescending { it.apiOk }.thenByDescending { it.worstRate }.thenByDescending { it.rate }.thenByDescending { it.full }.thenBy { if (it.avgMs <= 0) Long.MAX_VALUE else it.avgMs }

    fun rank(list: List<StrategyScore>): List<StrategyScore> = list.sortedWith(comparator)

    /** Diagnostic failures do not enter the recommendation list or archive. */
    fun recommendable(score: StrategyScore): Boolean =
        score.controlOk && score.ok > 0 && DpiStrategySafety.reason(score.line) == null

    fun recommendations(scores: Collection<StrategyScore>): List<StrategyScore> =
        rank(scores.filter(::recommendable))

    /** Keep the operator's shortlist compact. A repeatable full result always
     * precedes a quick-only candidate; no playback score is inferred. */
    fun stable(score:StrategyScore):Boolean =
        recommendable(score) && score.full && score.qualified && score.rounds>=3

    fun topSeven(scores:Collection<StrategyScore>):List<StrategyScore> =
        scores.filter(::recommendable).sortedWith(compareByDescending<StrategyScore> { stable(it) }
            .thenByDescending { it.full && it.rounds>=3 }.then(comparator)).take(7)


    // Uncertain quick-control results may be rechecked as finalists, but never
    // recommended or auto-applied until all controls pass twice.
    fun finalist(score: StrategyScore): Boolean = score.ok > 0 &&
        (score.controlOk || score.controlUncertain) && DpiStrategySafety.reason(score.line) == null


    fun bestForAuto(progress: SearchProgress, network: String, vpnActive: Boolean, scores: List<StrategyScore>): StrategyScore? =
        if (progress.verified && progress.finished && !progress.running && network.isNotEmpty() && progress.network == network && !vpnActive && !progress.ownVpn)
            rank(scores).firstOrNull { recommendable(it) && it.qualified && it.full && it.rounds >= 2 } else null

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
    val configKey: String = "",
    val checked: Int = 0,
    val accepted: Int = 0,
    val failedControl: Int = 0,
    val noTarget: Int = 0,
    val preExcluded: Int = 0,
    val baselineControls: List<String> = emptyList(),
    val ownVpn: Boolean = false,
    val finishedAt: Long = 0L,
)

/** Temporary byedpi children share Contour's UID. Only use the actual default
 * physical network, never a guessed underlay while the process is tunneled.
 * A stable Contour VPN may continue for other apps, but cannot be auto-replaced. */
internal data class DpiScanPath(val network: String, val owner: String?, val request: Long, val phase: VpnPhase) {
    val ownVpn get() = phase == VpnPhase.ACTIVE

    companion object {
        fun from(network: String, slot: VpnSlot): DpiScanPath? =
            if (network.isBlank() || slot.phase !in setOf(VpnPhase.IDLE, VpnPhase.ERROR, VpnPhase.ACTIVE)) null
            else if (slot.phase == VpnPhase.ACTIVE && slot.owner == null) null
            else DpiScanPath(network, slot.owner?.name, slot.request, slot.phase)
    }
}

/** Latest real outcome for each executed line (full result replaces quick).
 * Static rejects are counted separately and never probed or added to history. */
internal class DpiSearchLedger {
    private val latest = linkedMapOf<String, StrategyScore>()
    fun record(score: StrategyScore) {
        latest.remove(score.line)
        latest[score.line] = score
    }
    fun clear() = latest.clear()
    fun snapshot(): List<StrategyScore> = latest.values.toList().asReversed()
    fun progress(p: SearchProgress): SearchProgress = p.copy(
        checked = latest.size,
        accepted = latest.values.count(DpiScoring::recommendable),
        failedControl = latest.values.count { !it.controlOk },
        noTarget = latest.values.count { it.controlOk && !DpiScoring.recommendable(it) },
    )
}

/** Seven independent isolated strategies, with a separate bound on socket
 * fan-out; mobile permits the requested workers rather than silently clamping
 * to one. Both quick and full stages use the same bounded worker pool. */
internal object DpiSearchConcurrency {
    const val MAX_WORKERS = 7
    fun workers(requested: Int) = requested.coerceIn(1,MAX_WORKERS)
    fun probesPerWorker(requested: Int, mobile: Boolean): Int =
        ((if (mobile) 7 else 14) / workers(requested)).coerceIn(1, if (mobile) 3 else 4)

    suspend fun <T> forEach(items: List<T>, requested: Int, action: suspend (T) -> Unit) = coroutineScope {
        val gate = Semaphore(workers(requested))
        items.map { item -> async(Dispatchers.IO) {
            gate.withPermit { if (isActive) action(item) }
        } }.awaitAll()
        Unit
    }
}

/** Подбор стратегии: базовая проверка без обхода → быстрый прогон всех стратегий параллельно → полная проверка лучших. */
class DpiSearch(private val context: Context) {
    class Config(
        val sites: List<String>,
        val strategies: List<String>,
        val parallel: Int = DpiSearchConcurrency.MAX_WORKERS,
        val timeoutSec: Int = 5,
        val finalists: Int = 7,
        val sni: String = "google.com",
        val compareAllSites: Boolean = false,
        val settings: DpiConfig? = null,
        val preExcluded: Int = 0,
    )

    private val _progress = MutableStateFlow(SearchProgress())
    val progress: StateFlow<SearchProgress> = _progress.asStateFlow()
    private val _results = MutableStateFlow<List<StrategyScore>>(emptyList())
    val results: StateFlow<List<StrategyScore>> = _results.asStateFlow()

    private fun post(block: (SearchProgress) -> SearchProgress) { _progress.update(block) }

    private val ledger = DpiSearchLedger()
    private val _checks = MutableStateFlow<List<StrategyScore>>(emptyList())
    val checks: StateFlow<List<StrategyScore>> = _checks.asStateFlow()

    @Synchronized private fun publish(score: StrategyScore) {
        ledger.record(score)
        val rows = ledger.snapshot()
        _checks.value = rows
        _results.value = DpiScoring.recommendations(rows)
        post(ledger::progress)
    }

    @Synchronized fun prepare() {
        ledger.clear()
        _checks.value = emptyList()
        _results.value = emptyList()
        _progress.value = SearchProgress(running = true, phase = "Подготовка", message = "Проверяю сеть и доступность движка.")
    }

    fun finish(message: String) {
        post { it.copy(running = false, finished = true, verified = false, message = message) }
    }

    suspend fun run(config: Config) = coroutineScope {
        prepare()
        // Preserve the archive, but never auto-apply earlier results after a new failed attempt.
        context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).edit().remove("resultsNetwork").remove("resultsConfigKey").apply()
        val path = scanPath(context)
        if (path == null) {
            val message = if (vpnActive(context)) "Подбор не запущен: текущий VPN перехватывает сеть Контура или меняет состояние. Остановите его и повторите."
                else "Подбор не запущен: нет доступной обычной сети."
            finish(message); return@coroutineScope
        }
        val network = path.network
        if (!DpiEngine.available(context)) { post { SearchProgress(message = "byedpi недоступен на этом устройстве (нужен arm64).", finished = true) }; return@coroutineScope }
        if (config.sites.isEmpty()) { post { SearchProgress(message = "Выберите сайты для проверки.", finished = true) }; return@coroutineScope }
        fun checkNetwork() {
            if (scanPath(context) != path) throw NetworkChanged()
        }
        val settings = config.settings ?: DpiStore.load(context)
        val configKey = DpiEvidence.configKey(settings)
        val mobile = isCellular(context)
        post { SearchProgress(running = true, phase = "Проверка без обхода",
            message = "Проверяю реальные имена через обычный локальный SOCKS5, без принудительного адреса DoH." +
                if (path.ownVpn) " VPN других приложений не изменяется." else "", network = network, configKey = configKey,
            ownVpn = path.ownVpn) }
        val timeoutMs = config.timeoutSec * 1000
        val engines = ConcurrentLinkedQueue<DpiEngine>()
        var baseMsg = ""
        try {
            // Match the runtime SOCKS CONNECT by NAME. A fixed DoH A-record may
            // select a different CDN/DC or break cellular IPv6/NAT64. It is not
            // evidence for the actual named path used after selecting a strategy.
            val targets = config.sites.distinct()
            // Keep one separate ordinary SOCKS process for paired rechecks.
            // It uses no circumvention flags, is never a user traffic fallback,
            // and shares the same physical network and bounded probe budget.
            val baselineEngine = DpiEngine(context)
            engines += baselineEngine
            val base = withContext(Dispatchers.IO) {
                val err = baselineEngine.startIsolated(emptyList(),2500)
                if (err != null) { finish("Не удалось запустить проверочный byedpi: $err"); null }
                else {
                    val port = baselineEngine.port
                    val ordinary = checkAll(DpiSites.control, port, timeoutMs, 3, DpiControlGate.READ_LIMIT)
                    checkNetwork()
                    post { it.copy(baselineControls = DpiSites.control.map { host ->
                        "$host — " + (ordinary.firstOrNull { r -> r.host == host }?.reason ?: "нет ответа")
                    }, phase = "Проверка целевых узлов без обхода",
                        message = "Проверяю ${targets.size} целевых узлов перед подбором.") }
                    ordinary + checkAll(targets.filterNot { it in DpiSites.control }, port, timeoutMs, if (mobile) 3 else 5)
                }
            } ?: return@coroutineScope
            checkNetwork()
            if (!baselineEngine.isAlive) { finish("Обычный проверочный процесс завершился"); return@coroutineScope }
            val controlResults = DpiSites.control.map { host ->
                val result = base.firstOrNull { it.host == host }
                "$host — " + (result?.reason ?: "нет ответа")
            }
            val controls = base.filter { it.host in DpiSites.control && it.ok }.map { it.host }
            post { it.copy(baselineControls = controlResults) }
            // Lack of a normal reference does not erase target diagnostics.
            // It does, however, prevent recommendation or automatic application.
            val good = base.filter { it.host in targets && DpiEvidence.meetsCriterion(it) }.map { it.host }.toSet()
            val blocked = base.filter { it.host in targets && it.transportFailed }
            val denied = base.filter { it.host in targets && !it.ok && it.httpReachable }
            val baseAssess = DpiEvidence.assess(targets, controls, good, listOf(base), false)
            baseMsg = "Транспортные сбои: ${blocked.size}; HTTP-ответы без подтверждённого контента: ${denied.size}. " +
                "Узлов: ${targets.size}. Контроль без DPI: ${controls.size}/${DpiSites.control.size} доступно." +
                (if (controls.isEmpty()) " Только диагностика; применение не подтверждено." else " Все доступные узлы обязательны при полной проверке.") +
                " Проверяется исходный DNS/имя, не фиксированный IPv4." +
                (if (DpiEvidence.isYoutube(targets)) "\nYouTube: сайт ${if (baseAssess.websiteOk) "отвечает содержимым" else "не подтверждён"}, " +
                    "CDN ${if (baseAssess.mediaOk) "отвечает" else "не подтверждён"}; это не проверка видеовоспроизведения." else "") +
                (if (blocked.isNotEmpty()) "\n" + blocked.take(4).joinToString("\n") { it.host + " — " + it.reason } else "")
            post { it.copy(baselineBlocked = blocked.size, baselineTotal = targets.size, message = baseMsg) }
            // Even when a few website hosts answered, YouTube media can remain
            // unreachable. Do not exit until both essential paths were observed.
            val ordinaryGood = if (DpiEvidence.isYoutube(targets))
                baseAssess.websiteOk && baseAssess.mediaOk && good.containsAll(targets.filterNot(DpiEvidence::isMediaEdge))
            else blocked.isEmpty()
            if (ordinaryGood && !config.compareAllSites) {
                finish("Без обхода на локальном SOCKS не выявлено подтверждённого транспортного сбоя основных узлов. " +
                    "Работа приложения и видео не проверены.\n$baseMsg")
                return@coroutineScope
            }
            // Only a completed search makes this set eligible for the watchdog.
            val controlHosts = controls
            // Always sample the actual website, API and a media edge, not just
            // whichever happened to fail in the first baseline.
            val quickSites = DpiEvidence.quickSites(targets, 6)
            val strategies = DpiStrategySafety.usable(config.strategies)
            val excluded = config.preExcluded + config.strategies.distinct().size - strategies.size
            post { it.copy(preExcluded = excluded) }
            if (strategies.isEmpty()) { finish("Нет допустимых стратегий: исключены конфликтующие разрезы ($excluded)."); return@coroutineScope }
            val quick = ConcurrentLinkedQueue<StrategyScore>()
            val effectiveParallel = DpiSearchConcurrency.workers(config.parallel)
            val probeParallel = DpiSearchConcurrency.probesPerWorker(effectiveParallel, mobile)
            post { it.copy(phase = "Быстрый прогон", done = 0, total = strategies.size,
                preExcluded = excluded, message = "Стратегий: ${strategies.size}, исключено до сетевой проверки: $excluded, параллельно: $effectiveParallel" +
                    " · запросов на стратегию: $probeParallel. Быстро: целевые узлы и один контроль. Полная проверка лучших: все контрольные узлы.\n$baseMsg") }
            DpiSearchConcurrency.forEach(strategies, effectiveParallel) { line ->
                checkNetwork()
                val score = evaluate(engines, line, quickSites, targets, controlHosts, good, timeoutMs, settings, probeParallel, baselineEngine.port, full = false, checkNetwork = ::checkNetwork)
                checkNetwork()
                quick += score
                post { it.copy(done = it.done + 1) }
                publish(score)
            }

            // Full verification uses two independent rounds on all selected named
            // targets and baseline-good controls. Extend to the next batch if
            // the first finalists cannot confirm the website/CDN or preserve control.
            checkNetwork()
            val candidates = if (controlHosts.isEmpty()) emptyList() else DpiScoring.rank(quick.toList()).filter(DpiScoring::finalist)
                .take(config.finalists.coerceIn(1, 12) * 3)
            val fullResults = ConcurrentLinkedQueue<StrategyScore>()
            for (batch in candidates.chunked(config.finalists.coerceIn(1, 7))) {
                checkNetwork()
                post { it.copy(phase = "Три полных прогона", done = fullResults.size, total = fullResults.size + batch.size,
                    message = "Проверяю все ${targets.size} узлов и контрольные сайты повторно.\n$baseMsg") }
                DpiSearchConcurrency.forEach(batch, effectiveParallel) { candidate ->
                    checkNetwork()
                    val score = evaluate(engines, candidate.line, targets, targets, controlHosts,
                        good, timeoutMs, settings, probeParallel, baselineEngine.port, full = true, checkNetwork = ::checkNetwork)
                    checkNetwork()
                    fullResults += score
                    post { it.copy(done = it.done + 1) }
                    publish(score)
                }
                if (fullResults.count { it.qualified } >= config.finalists.coerceIn(1,7)) break
            }
            checkNetwork()
            val rejected = _progress.value.failedControl
            val ranked = DpiScoring.recommendations(fullResults) +
                DpiScoring.recommendations(quick.filter { q -> fullResults.none { it.line == q.line } })
            _results.value = ranked
            val best = ranked.firstOrNull { it.qualified }
            // A search with no recommendation must not erase the previous archive.
            // Its network/config receipt was already invalidated on start.
            if (ranked.isNotEmpty()) save(ranked, network, targets, configKey)
            post { it.copy(running = false, finished = true, verified = best != null, finishedAt = System.currentTimeMillis(),
                message = if (best == null) "Подтверждённой стратегии нет. Отсеяно по контролю/запуску: $rejected; до сетевой проверки: $excluded. Частичные результаты требуют повторного контроля.\n$baseMsg"
                          else "Подтверждено в трёх прогонах: ${best.ok} из ${best.total}. Отсеяно по контролю/запуску: $rejected. " +
                              "Проверен локальный SOCKS5; фактическое воспроизведение YouTube в приложении ещё нужно подтвердить.") }
        } catch (_: NetworkChanged) {
            _results.value = emptyList()
            post { it.copy(running = false, finished = true, verified = false, message = "Сеть или VPN изменились. Подбор остановлен; начните заново. Показанные проверки не действуют для новой сети.") }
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

    private fun checkAll(hosts: List<String>, port: Int, timeoutMs: Int, concurrency: Int, readLimit: Int = 64 * 1024): List<DpiProbe.Result> {
        if (hosts.isEmpty()) return emptyList()
        val pool = java.util.concurrent.Executors.newFixedThreadPool(concurrency.coerceAtMost(hosts.size).coerceAtLeast(1))
        try {
            val futures = hosts.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, port, timeoutMs, readLimit) } }
            return futures.map { it.get() }
        } finally { pool.shutdownNow() }
    }

    private fun evaluate(engines: ConcurrentLinkedQueue<DpiEngine>, line: String, sites: List<String>,
                         targets: List<String>, controls: List<String>, baselineGood: Set<String>,
                         timeoutMs: Int, settings: DpiConfig, probeParallel: Int, ordinaryPort: Int,
                         full: Boolean, checkNetwork: () -> Unit): StrategyScore {
        val args = settings.copy(line = line, useSimple = false).args(0).drop(2)
        val rounds = mutableListOf<List<DpiProbe.Result>>()
        val measuredTargets = if (full) targets else sites.filter { it in targets }
        val measuredControls = if (full) controls else controls.take(1)
        var warning = false
        var rejection: DpiControlGate.Round? = null
        repeat(if (full) 3 else 1) {
            checkNetwork()
            var engineError = ""
            val result = withEngine(engines, args, onError = { engineError = it }) { engine, port ->
                fun targetProbe(hosts: List<String>) = checkAll(hosts, port, timeoutMs, probeParallel)
                fun controlProbe(hosts: List<String>) = checkAll(hosts, port, timeoutMs, probeParallel, DpiControlGate.READ_LIMIT)
                fun ordinaryProbe(hosts: List<String>): List<DpiProbe.Result> {
                    checkNetwork()
                    return checkAll(hosts, ordinaryPort, timeoutMs, probeParallel, DpiControlGate.READ_LIMIT)
                }
                val round = if (full) DpiControlGate.controlFirst(measuredControls, measuredTargets,
                    probe = ::targetProbe, invalid = { checkNetwork(); !engine.isAlive },
                    direct = ::ordinaryProbe, controlProbe = ::controlProbe)
                else {
                    // Restore the original quick-stage purpose: actually measure
                    // service targets before scoring one representative control.
                    // Do not substitute a control failure for zero target results.
                    DpiControlGate.quickRound(measuredControls, measuredTargets,
                        { hosts -> targetProbe(hosts).also { checkNetwork() } }, ::controlProbe, ::ordinaryProbe)
                }
                warning = warning || engine.splitOrderError
                round
            } ?: return StrategyScore(line, 0, measuredTargets.size, 0, false, full,
                note = engineError.ifBlank { "процесс не запустился или строка не принята" }, targetChecked = 0)
            checkNetwork()
            rounds += result.results
            if (result.error != null) {
                rejection = result
                // No point spending another full round on unavailable controls.
                if (full) return score(line, measuredTargets, targets, measuredControls, baselineGood,
                    rounds, full, warning, rejection)
            }
        }
        return score(line, measuredTargets, targets, measuredControls, baselineGood, rounds, full, warning, rejection)
    }

    private fun score(line: String, measuredTargets: List<String>, targets: List<String>, controls: List<String>,
                      baselineGood: Set<String>, rounds: List<List<DpiProbe.Result>>, full: Boolean,
                      warning: Boolean, rejection: DpiControlGate.Round?): StrategyScore {
        val assessment = DpiEvidence.assess(measuredTargets, controls, baselineGood, rounds, full)
        val measured = rounds.flatten().filter { it.host in measuredTargets }
        val successMs = measured.filter { it.host in assessment.passed }.map { it.ms }
        val measuredHosts = measured.map { it.host }.toSet()
        val failed = measuredTargets.filter { it in measuredHosts && it !in assessment.passed }.map { host ->
            val reasons = measured.filter { it.host == host }.filterNot(DpiEvidence::meetsCriterion).map { it.reason }.distinct()
            "$host — " + reasons.joinToString("; ").ifBlank { "нет повторного подтверждения" }
        }
        val summary = if (full && DpiEvidence.isYoutube(targets)) {
            "Сайт: ${if (assessment.websiteOk) "OK" else "не подтверждён"} · API HTTPS: ${if (assessment.apiOk) "OK" else "нет"} · CDN HTTPS: " +
                (if (assessment.mediaOk) "ответ получен (не видео)" else "не подтверждён") +
                if (!assessment.noRegression) " · потеря ранее доступного узла" else ""
        } else if (full && !assessment.noRegression) "потеря ранее доступного узла" else ""
        val earlier = if (full && rejection != null) measured.filter(DpiEvidence::meetsCriterion).map { it.host }.distinct().size else 0
        val notes = listOfNotNull(rejection?.error, summary.takeIf { it.isNotBlank() },
            if (earlier > assessment.passed.size) "В выполненной части прогона ответили $earlier узлов; полная проверка не завершена." else null,
            if (warning) "Движок отменил часть разрезов; результат оценён по ответам сети." else null)
        val controlFailed = rejection?.results.orEmpty().filter { it.host in controls && !it.ok }
            .map { "${it.host} — ${it.reason}" }
        return StrategyScore(line, assessment.passed.size, measuredTargets.size, if (successMs.isEmpty()) 0 else successMs.average().toLong(),
            assessment.controlsOk && rejection == null, full, controlFailed + failed, notes.joinToString(". "),
            assessment.qualified && rejection == null, rounds.size, assessment.websiteOk, assessment.mediaOk,
            controlUncertain = rejection?.uncertain == true, targetChecked = measuredHosts.size,
            apiOk = assessment.apiOk, worstRate = assessment.worstRate)
    }

    private fun <T> withEngine(engines: ConcurrentLinkedQueue<DpiEngine>, extra: List<String>, onError: (String) -> Unit = {}, block: (DpiEngine, Int) -> T): T? {
        val engine = DpiEngine(context)
        engines += engine
        try {
            val err = engine.startIsolated(extra, 2500)
            val port = engine.port
            if (err != null) { onError(err); return null }
            val result = block(engine, port)
            if (!engine.isAlive) { onError("Проверочный процесс завершился"); return null }
            return result
        } finally {
            engine.stop()
            engines -= engine
        }
    }

    private class NetworkChanged : CancellationException("Сеть изменилась")

    private fun save(list: List<StrategyScore>, network: String, sites: List<String>, configKey: String) {
        val arr = JSONArray()
        DpiScoring.topSeven(list).forEach { s ->
            arr.put(JSONObject().put("line", s.line).put("ok", s.ok).put("total", s.total).put("ms", s.avgMs).put("control", s.controlOk).put("full", s.full)
                .put("failed", JSONArray(s.failed)).put("note", s.note).put("qualified", s.qualified).put("rounds", s.rounds)
                .put("websiteOk", s.websiteOk).put("mediaOk", s.mediaOk).put("targetChecked",s.targetChecked).put("apiOk",s.apiOk).put("worstRate",s.worstRate))
        }
        context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).edit().putString("results", arr.toString()).putLong("resultsAt", System.currentTimeMillis())
            .putString("resultsNetwork", network).putString("resultsConfigKey", configKey).putString("searchSites", sites.joinToString(" ")).apply()
    }

    companion object {
        fun loadSaved(context: Context): List<StrategyScore> = try {
            val a = JSONArray(context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE).getString("results", "[]"))
            (0 until a.length()).map { i ->
                val o = a.getJSONObject(i)
                StrategyScore(o.getString("line"), o.getInt("ok"), o.getInt("total"), o.optLong("ms"), o.optBoolean("control", false), o.optBoolean("full"),
                    o.optJSONArray("failed")?.let { f -> (0 until f.length()).map { f.getString(it) } } ?: emptyList(),
                    o.optString("note"), o.optBoolean("qualified", false), o.optInt("rounds", 0), o.optBoolean("websiteOk"), o.optBoolean("mediaOk"), targetChecked = o.optInt("targetChecked",o.getInt("total")), apiOk=o.optBoolean("apiOk"), worstRate=o.optDouble("worstRate",0.0))
            }
        } catch (e: Exception) { emptyList() }

        fun loadSavedForNetwork(context: Context, settings: DpiConfig = DpiStore.load(context)): List<StrategyScore> {
            val prefs = context.getSharedPreferences("dpi_bypass", Context.MODE_PRIVATE)
            val current = networkKey(context)
            return if (current.isNotEmpty() && current == prefs.getString("resultsNetwork", "") &&
                DpiEvidence.configKey(settings) == prefs.getString("resultsConfigKey", "") &&
                System.currentTimeMillis() - prefs.getLong("resultsAt", 0L) in 0L..86_400_000L) loadSaved(context).filter { it.controlOk && it.qualified && it.rounds >= 2 && DpiStrategySafety.reason(it.line) == null } else emptyList()
        }

        private fun scanPath(context: Context): DpiScanPath? =
            DpiScanPath.from(DpiControlGate.network(context), VpnSessionManager.state.value)

        fun networkKey(context: Context): String = try {
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            val n = ms.contour.scope.network.PhysicalNetwork.select(cm, validatedOnly = false)
            if (n == null) "" else ms.contour.scope.network.PhysicalNetwork.key(cm, n)
        } catch (_: Exception) { "" }

        fun isCellular(context: Context): Boolean = try {
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            cm.getNetworkCapabilities(cm.activeNetwork)?.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) == true
        } catch (_: Exception) { false }

        fun vpnActive(context: Context): Boolean {
            if (ms.contour.scope.vpn.session.VpnSessionManager.state.value.phase.occupies) return true
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            return cm.getNetworkCapabilities(cm.activeNetwork)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true
        }
    }
}
