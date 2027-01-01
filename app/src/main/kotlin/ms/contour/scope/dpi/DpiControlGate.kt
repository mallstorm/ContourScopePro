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

    internal data class Round(val results: List<DpiProbe.Result>, val error: String?)
    internal fun controlFirst(controls: List<String>, targets: List<String>,
                              probe: (List<String>) -> List<DpiProbe.Result>, invalid: () -> Boolean = { false }): Round {
        if (controls.isEmpty()) return Round(emptyList(), "Нет контрольных узлов")
        val checked = probe(controls)
        val failed = controls.filter { h -> checked.none { it.host == h && it.ok } }
        if (invalid()) return Round(checked, "Движок отменил разрезы: обратный порядок позиций")
        if (failed.isNotEmpty()) return Round(checked, "Контроль не пройден: " + failed.joinToString(", "))
        val remaining = targets.filterNot { it in controls }
        return Round(checked + if (remaining.isEmpty()) emptyList() else probe(remaining), null)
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
        val controls = DpiSites.control
        var err = ""
        fun sample(args: List<String>, hosts: List<String>): List<DpiProbe.Result>? {
            if (network(context) != net) { err = "Сеть изменилась"; return null }
            val engine = DpiEngine(context)
            val pool = Executors.newFixedThreadPool(hosts.size.coerceAtLeast(1))
            return try {
                val port = DpiEngine.freePort()
                val start = engine.start(listOf("-i127.0.0.1", "-p$port") + args, 2500)
                if (start != null) { err = "Стратегия не запустилась: $start"; null }
                else {
                    val requests = hosts.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, port, 4000, 4096) } }
                    val results = requests.map { it.get() }
                    if (engine.splitOrderError) { err = "Движок отменил разрезы: нарушен порядок позиций"; null }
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
        val first = sample(args, available) ?: return Verdict(false, err)
        if (available.any { h -> first.none { it.host == h && it.ok } })
            return Verdict(false, "Контроль не пройден: " + available.filter { h -> first.none { it.host == h && it.ok } }.joinToString(", "), available)
        val second = sample(args, available) ?: return Verdict(false, err)
        val verdict = assess(controls, baseline, listOf(first, second))
        if (verdict.ok && network(context) == net) {
            receipt = Receipt(identity(cfg, net), SystemClock.elapsedRealtime(), verdict)
            return verdict
        }
        return if (verdict.ok) Verdict(false, "Сеть изменилась") else verdict
    }
}
