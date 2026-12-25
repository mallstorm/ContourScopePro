package ms.contour.scope.smartdns

import android.net.Network
import android.content.Context
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import ms.contour.scope.diagnostics.BlockingProbe
import ms.contour.scope.diagnostics.HostProbe
import ms.contour.scope.diagnostics.Reading
import ms.contour.scope.diagnostics.Service

internal data class DnsMatrixAttempt(val original: DnsProfile, val resolver: DnsProfile, val transport: String) {
    val key: String get() = "${original.id}:$transport"
}

internal data class DnsMatrixHost(val service: String, val probe: HostProbe, val dnsDetail: String) {
    val codes: List<Int> get() = probe.addresses.flatMap { a -> a.steps.mapNotNull { it.http } }.distinct()
    // A redirect, unauthenticated API or server refusal is not proof of access.
    val ok: Boolean get() = codes.any { it in 200..299 }
    val responded: Boolean get() = codes.isNotEmpty()
    val dnsOk: Boolean get() = probe.dns.reading == Reading.OK
}

internal data class DnsMatrixRow(val attempt: DnsMatrixAttempt, val preflight: String,
    val preflightMs: Long, val hosts: List<DnsMatrixHost>, val controlOk: Boolean, val expected: Int) {
    val reachable: Int get() = hosts.count { it.ok }
    val responded: Int get() = hosts.count { it.responded }
    val dnsCount: Int get() = hosts.count { it.dnsOk }
    val dnsMedian: Long get() = hosts.filter { it.dnsOk }.map { it.probe.dns.ms }.sorted().let {
        if (it.isEmpty()) Long.MAX_VALUE else it[it.size / 2]
    }
}

internal object SmartDnsMatrix {
    fun attempts(profiles: List<DnsProfile>): List<DnsMatrixAttempt> = profiles.flatMap { p ->
        listOfNotNull(p.doh?.let { DnsMatrixAttempt(p, p.copy(dot = null, doq = null), "DoH") },
            p.dot?.let { DnsMatrixAttempt(p, p.copy(doh = null, doq = null), "DoT") },
            p.doq?.let { DnsMatrixAttempt(p, p.copy(doh = null, dot = null), "DoQ") })
    }

    fun rank(rows: List<DnsMatrixRow>): List<DnsMatrixRow> = rows.sortedWith(
        compareByDescending<DnsMatrixRow> { it.controlOk }.thenByDescending { it.reachable }
            .thenByDescending { it.responded }.thenByDescending { it.dnsCount }.thenBy { it.dnsMedian }
            .thenBy { it.preflightMs }.thenBy { it.attempt.key })

    suspend fun run(context: Context, network: Network, attempts: List<DnsMatrixAttempt>, services: List<Service>,
        unchanged: () -> Boolean, onRow: (DnsMatrixRow) -> Unit) = coroutineScope {
        val gate = Semaphore(3)
        val count = services.sumOf { it.targets.size }
        attempts.map { attempt ->
            async {
                val row = withContext(Dispatchers.IO) {
                    gate.withPermit {
                        val job = currentCoroutineContext().job
                        fun guard() { job.ensureActive(); if (!unchanged()) throw CancellationException("Сеть сменилась") }
                        guard()
                        val started = android.os.SystemClock.elapsedRealtime()
                        val session = try {
                            attempt.resolver.doq?.let { DoqDiagnostic.open(context, network, it) }
                        } catch (e: Exception) {
                            if (e is CancellationException || e is InterruptedException) throw e
                            guard()
                            return@withPermit DnsMatrixRow(attempt, e.message ?: "DoQ недоступен",
                                android.os.SystemClock.elapsedRealtime() - started, emptyList(), false, count)
                        }
                        session.use {
                        fun resolve(host: String): DnsAddresses = if (session != null)
                            SmartDnsClient.resolveWith { type -> session.lookup(host, type) }
                        else SmartDnsClient.resolve(network, attempt.resolver, host)
                        val check = if (session != null) SmartDnsPreflight.check { session.lookup(SmartDnsPreflight.HOST, 1) }
                            else SmartDnsClient.preflight(network, attempt.resolver)
                        val duration = android.os.SystemClock.elapsedRealtime() - started
                        guard()
                        if (!check.ok) DnsMatrixRow(attempt, check.detail, duration, emptyList(), false, count)
                        else {
                            val hosts = services.flatMap { service ->
                                service.targets.map { target ->
                                    guard()
                                    var detail = ""
                                    val probe = BlockingProbe.probe(target, { h ->
                                        resolve(h).let { detail = it.details; it.ips }
                                    }, { network.socketFactory.createSocket() }, ::guard)
                                    DnsMatrixHost(service.title, probe, detail)
                                }
                            }
                            guard()
                            DnsMatrixRow(attempt, check.detail, duration, hosts, true, count)
                        }
                        }
                    }
                }
                onRow(row)
            }
        }.awaitAll()
    }
}
