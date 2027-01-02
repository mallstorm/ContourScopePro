package ms.contour.scope.dpi

import android.content.Context
import android.net.ConnectivityManager
import android.os.SystemClock
import ms.contour.scope.network.PhysicalNetwork
import java.util.concurrent.Executors

/** Control evidence is independent of target-site success. A refused or stale
 * control check must never authorize replacing the running strategy. */
internal object DpiControlGate {
    data class Verdict(val ok: Boolean, val message: String, val controls: List<String> = emptyList())
    private data class Receipt(val identity: String, val at: Long, val verdict: Verdict)
    @Volatile private var receipt: Receipt? = null
    private const val MAX_AGE = 300_000L
    const val READ_LIMIT = 4096
    const val TIMEOUT_MS = 6000

    /** Conservative: the app's actual default network must be physical, not a VPN.
     * The normal Contour tunnels exclude the Contour process itself. */
    fun network(context: Context): String = try {
        val manager = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val active = manager.activeNetwork
        if (active != null && PhysicalNetwork.eligible(manager, active, false)) PhysicalNetwork.key(manager, active) else ""
    } catch (_: Exception) { "" }

    internal fun assess(controls: List<String>, baseline: List<DpiProbe.Result>, rounds: List<List<DpiProbe.Result>>): Verdict {
        val available = controls.filter { host -> baseline.any { it.host == host && it.ok } }
        if (available.isEmpty()) return Verdict(false, "Контрольные сайты недоступны даже без DPI")
        val failed = available.filter { host -> rounds.size < 2 || rounds.any { r -> r.none { it.host == host && it.ok } } }
        if (failed.isNotEmpty()) return Verdict(false, "Контроль не пройден: " + failed.joinToString(", "), available)
        return Verdict(true, "Контроль: сохранены все доступные без DPI узлы (${available.size}/${controls.size})", available)
    }

    internal data class Round(val results: List<DpiProbe.Result>, val error: String?, val uncertain: Boolean = false)

    /** A single failure is not a demonstrated regression. Compare only failed
     * controls on the ordinary path and retry once on the candidate. A fresh
     * ordinary success plus a repeated candidate failure is a real regression.
     * If both paths fail, the control is inconclusive, not evidence of bad DPI.
     * No uncertain result can authorize applying a strategy. */
    internal fun confirm(controls: List<String>, first: List<DpiProbe.Result>,
                         direct: (List<String>) -> List<DpiProbe.Result>,
                         retry: (List<String>) -> List<DpiProbe.Result>): Round {
        if (controls.isEmpty()) return Round(first, "Нет доступных контрольных узлов", true)
        val failed = controls.filter { h -> first.none { it.host == h && it.ok } }
        if (failed.isEmpty()) return Round(first, null)
        val ordinary = direct(failed)
        val repeated = retry(failed)
        val latest = first.filterNot { it.host in failed } + repeated
        val remaining = failed.filter { h -> repeated.none { it.host == h && it.ok } }
        if (remaining.isEmpty()) return Round(latest, null)
        val regression = remaining.filter { h -> ordinary.any { it.host == h && it.ok } }
        val uncertain = remaining.filterNot { it in regression }
        val message = listOfNotNull(
            regression.takeIf { it.isNotEmpty() }?.let { "Повторный отказ только с DPI: " + it.joinToString(", ") },
            uncertain.takeIf { it.isNotEmpty() }?.let { "Контроль не подтверждён и без DPI: " + it.joinToString(", ") }
        ).joinToString(". ")
        return Round(latest, message, regression.isEmpty())
    }

    /** Restore quick measurement: target response is real even when the
     * representative control cannot be confirmed. Only the full stage and
     * independent apply gate certify all ordinary controls. */
    internal fun quickRound(controls: List<String>, targets: List<String>,
                            probe: (List<String>) -> List<DpiProbe.Result>,
                            controlProbe: (List<String>) -> List<DpiProbe.Result>,
                            direct: (List<String>) -> List<DpiProbe.Result>): Round {
        val targetResults = probe(targets)
        val checked = confirm(controls, controlProbe(controls), direct, controlProbe)
        return checked.copy(results = targetResults + checked.results.filterNot { r -> r.host in targets })
    }

    /** Full stage: all available controls before target traffic. Quick stage
     * separately measures targets and one representative control. */
    internal fun controlFirst(controls: List<String>, targets: List<String>,
                              probe: (List<String>) -> List<DpiProbe.Result>,
                              invalid: () -> Boolean = { false },
                              direct: ((List<String>) -> List<DpiProbe.Result>)? = null,
                              controlProbe: (List<String>) -> List<DpiProbe.Result> = probe): Round {
        if (controls.isEmpty()) return Round(emptyList(), "Нет контрольных узлов", true)
        val checked = controlProbe(controls)
        if (invalid()) return Round(checked, "Проверочный процесс завершился")
        val result = if (direct != null) confirm(controls, checked, direct, controlProbe)
            else {
                val failed = controls.filter { h -> checked.none { it.host == h && it.ok } }
                Round(checked, if (failed.isEmpty()) null else "Контроль не пройден: " + failed.joinToString(", "))
            }
        if (invalid()) return Round(result.results, "Проверочный процесс завершился")
        if (result.error != null) return result
        val remaining = targets.filterNot { it in controls }
        return Round(result.results + if (remaining.isEmpty()) emptyList() else probe(remaining), null)
    }

    internal fun persistedWhileEditing(saved: DpiConfig, draft: DpiConfig): DpiConfig =
        draft.copy(line = saved.line, useSimple = saved.useSimple, simple = saved.simple,
            sni = saved.sni, hostsOnly = saved.hostsOnly, hosts = saved.hosts, history = saved.history)

    internal fun strategyDiffers(saved: DpiConfig, draft: DpiConfig): Boolean =
        persistedWhileEditing(saved, draft) != draft

    fun identity(cfg: DpiConfig, net: String): String =
        net + "\u0000" + DpiEvidence.configKey(cfg) + "\u0000" + cfg.effectiveLine()
    fun verified(context: Context, cfg: DpiConfig): Boolean {
        val net = network(context)
        val current = receipt ?: return false
        return net.isNotBlank() && current.identity == identity(cfg, net) &&
            SystemClock.elapsedRealtime() - current.at in 0L..MAX_AGE && current.verdict.ok
    }
    fun verifiedControls(context: Context, cfg: DpiConfig): List<String> {
        val net = network(context)
        return receipt?.takeIf { net.isNotBlank() && it.identity == identity(cfg, net) }?.verdict?.controls.orEmpty()
    }

    /** Check on temporary local SOCKS ports without stopping existing DPI/VPN. */
    fun verify(context: Context, cfg: DpiConfig, force: Boolean = false): Verdict {
        val line = if (cfg.useSimple) cfg.simple.toLine() else cfg.line
        DpiStrategySafety.reason(line)?.let { return Verdict(false, it) }
        val net = network(context)
        if (net.isBlank()) return Verdict(false, "Для проверки контроля нужна обычная сеть без внешнего VPN")
        if (!force && verified(context, cfg)) receipt?.let { if (it.identity == identity(cfg, net)) return it.verdict }
        // A failed fresh check must not leave an older receipt for this exact strategy usable.
        if (receipt?.identity == identity(cfg,net)) receipt = null
        val controls = DpiSites.control
        var err = ""
        fun sample(args: List<String>, hosts: List<String>): List<DpiProbe.Result>? {
            if (network(context) != net) { err = "Сеть изменилась"; return null }
            val engine = DpiEngine(context)
            val pool = Executors.newFixedThreadPool(hosts.size.coerceAtLeast(1))
            return try {
                val start = engine.startIsolated(args, 2500)
                val port = engine.port
                if (start != null) { err = "Стратегия не запустилась: $start"; null }
                else {
                    val requests = hosts.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, port, TIMEOUT_MS, READ_LIMIT) } }
                    val results = requests.map { it.get() }
                    // A split-cancel warning concerns one packet; it is not a process or access failure.
                    if (!engine.isAlive) { err = "Проверочный процесс завершился"; null }
                    else if (network(context) != net) { err = "Сеть изменилась"; null }
                    else results
                }
            } catch (x: Exception) {
                err = "Не удалось проверить контроль: " + (x.message ?: x.javaClass.simpleName).take(100); null
            } finally { pool.shutdownNow(); engine.stop() }
        }
        val baseline = sample(emptyList(), controls) ?: return Verdict(false, err)
        val available = controls.filter { host -> baseline.any { it.host == host && it.ok } }
        if (available.isEmpty()) return Verdict(false, "Контрольные сайты недоступны даже без DPI")
        val args = cfg.args(0).drop(2)
        val rounds = mutableListOf<List<DpiProbe.Result>>()
        repeat(2) {
            val first = sample(args, available) ?: return Verdict(false, err, available)
            val checked = confirm(available, first,
                direct = { hosts -> sample(emptyList(), hosts).orEmpty() },
                retry = { hosts -> sample(args, hosts).orEmpty() })
            if (network(context) != net) return Verdict(false, "Сеть изменилась", available)
            if (checked.error != null) return Verdict(false, checked.error, available)
            rounds += checked.results
        }
        val verdict = assess(controls, baseline, rounds)
        if (verdict.ok && network(context) == net) {
            receipt = Receipt(identity(cfg, net), SystemClock.elapsedRealtime(), verdict)
            return verdict
        }
        return if (verdict.ok) Verdict(false, "Сеть изменилась") else verdict
    }
}
