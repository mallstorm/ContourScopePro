package ms.contour.scope.smartdns

import android.content.Context
import android.net.Network
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import ms.contour.scope.diagnostics.BlockingProbe
import ms.contour.scope.diagnostics.ServiceCatalog
import ms.contour.scope.diagnostics.Assessment

internal data class DnsHealth(val id: String, val checks: List<Pair<String, SmartDnsPreflight.Result>>) {
    val responds: Boolean get() = checks.any { it.second.ok }
    val detail: String get() = checks.joinToString(" · ") { (transport, result) -> "$transport: ${result.detail}" }
}

internal object DnsAvailability {
    private const val PREFS = "smart-dns-availability"
    private const val ENABLED = "enabled"
    private const val DISABLED = "disabled"

    internal fun overlay(catalog: DnsCatalog, enabled: Set<String>, disabled: Set<String>): DnsCatalog {
        val rows = catalog.diagnostics.map { row ->
            row.copy(diagnosticOnly = when (row.id) {
                in disabled -> true
                in enabled -> false
                else -> row.diagnosticOnly
            })
        }
        return catalog.copy(providers = rows.filterNot { it.diagnosticOnly }, diagnostics = rows)
    }
    fun apply(context: Context, catalog: DnsCatalog): DnsCatalog {
        val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        return overlay(catalog, prefs.getStringSet(ENABLED, emptySet()).orEmpty(),
            prefs.getStringSet(DISABLED, emptySet()).orEmpty())
    }

    @Synchronized fun setEnabled(context: Context, id: String, checked: Boolean) {
        val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val on = prefs.getStringSet(ENABLED, emptySet()).orEmpty().toMutableSet()
        val off = prefs.getStringSet(DISABLED, emptySet()).orEmpty().toMutableSet()
        if (checked) { on.add(id); off.remove(id) } else { off.add(id); on.remove(id) }
        prefs.edit().putStringSet(ENABLED, on).putStringSet(DISABLED, off).apply()
    }

    /** Two failed attempts per usable transport and a healthy independent control are required.
     * A service HTTP refusal does not mean that its DNS provider is down. DoQ is diagnostic only.
     */
    internal fun toDisable(rows: List<DnsHealth>, controlHealthy: Boolean, complete: Boolean): Set<String> =
        if (!controlHealthy || !complete) emptySet()
        else rows.filter { it.checks.isNotEmpty() && !it.responds }.map { it.id }.toSet()

    fun savedCheckCount(context: Context): Int =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).all.count { (key, value) ->
            key.startsWith("health:") && value is String && value.isNotBlank()
        }

    fun note(context: Context, id: String): String =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString("health:$id", "").orEmpty()

    fun record(context: Context, results: List<DnsHealth>, controlHealthy: Boolean): Set<String> {
        val disabled = toDisable(results, controlHealthy, true)
        val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val stamp = java.time.Instant.now().toString()
        val edit = prefs.edit()
        results.forEach {
            edit.putString("health:${it.id}", "$stamp · ${it.detail}" +
                if (!controlHealthy) " · контроль сети не прошёл, выбор не изменён" else if (it.id in disabled) " · отключён после повторной проверки" else "")
        }
        edit.apply()
        disabled.forEach { setEnabled(context, it, false) }
        return disabled
    }

    suspend fun scan(network: Network, rows: List<DnsProfile>, unchanged: () -> Boolean, onRow: (DnsHealth) -> Unit): Pair<List<DnsHealth>, Boolean> = coroutineScope {
        val gate = Semaphore(3)
        fun control(): Boolean = BlockingProbe.assess(BlockingProbe.probe(ServiceCatalog.control,
            { network.getAllByName(it).toList() }, { network.socketFactory.createSocket() },
            { if (!unchanged()) throw CancellationException("Сеть сменилась") })) == Assessment.REACHABLE
        val before = withContext(Dispatchers.IO) { control() }
        val results = rows.map { p ->
            async {
                val result = withContext(Dispatchers.IO) {
                    gate.withPermit {
                        val job = currentCoroutineContext().job
                        fun guard() { job.ensureActive(); if (!unchanged()) throw CancellationException("Сеть сменилась") }
                        val transports = listOfNotNull(p.doh?.let { "DoH" to p.copy(dot = null, doq = null) },
                            p.dot?.let { "DoT" to p.copy(doh = null, doq = null) })
                        DnsHealth(p.id, transports.map { (label, resolver) ->
                            guard()
                            val first = SmartDnsClient.preflight(network, resolver)
                            guard()
                            val confirmed = if (first.ok) first else SmartDnsClient.preflight(network, resolver)
                            guard()
                            label to confirmed
                        })
                    }
                }
                onRow(result)
                result
            }
        }.awaitAll()
        val after = withContext(Dispatchers.IO) { control() }
        if (!unchanged()) throw CancellationException("Сеть сменилась")
        results to (before && after)
    }
}
