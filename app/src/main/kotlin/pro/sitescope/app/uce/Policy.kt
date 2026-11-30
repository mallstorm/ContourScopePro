package pro.sitescope.app.uce

import kotlin.math.roundToInt
import kotlin.math.sqrt

/** Переходы статусов: скорость не делает сервер мёртвым, одна неудача — тоже. */
object StatusPolicy {
    const val DEAD_FAILURES = 3
    /** Неудачи должны быть разнесены по времени, иначе это один и тот же сетевой сбой. */
    const val DEAD_SPAN_MS = 10L * 60 * 1000
    const val MIN_FAILURE_GAP_MS = 60L * 1000
    private const val HISTORY = 20

    fun apply(server: ServerRecord, result: CheckResult): ServerRecord {
        if (result.quarantine) return server.copy(
            checkedAt = result.at, lastError = result.reason, score = 0, nextCheckAt = result.at + 24 * 3_600_000L,
            status = if (server.blocked) ServerStatus.BLOCKLISTED else ServerStatus.QUARANTINED)
        if (result.outcome == Outcome.INCONCLUSIVE) {
            return server.copy(
                checkedAt = result.at, lastError = result.reason,
                status = if (server.checks == 0 || server.status == ServerStatus.UNTESTED) ServerStatus.INCONCLUSIVE else server.status,
                nextCheckAt = result.at + 5 * 60_000
            )
        }
        val updated = when (result.outcome) {
            Outcome.REACHABLE_ONLY -> server.copy(
                checkedAt = result.at, lastError = result.reason,
                status = if (server.successes > 0) server.status else ServerStatus.REACHABLE
            )
            Outcome.SUCCESS -> {
                val latencies = (server.recentLatencies + result.latencyMs.coerceAtLeast(0)).takeLast(HISTORY)
                server.copy(
                    checkedAt = result.at, successAt = result.at,
                    aliveSince = if (server.failureStreak > 0 || server.aliveSince == 0L) result.at else server.aliveSince,
                    checks = server.checks + 1, successes = server.successes + 1, failureStreak = 0, firstFailureAt = 0,
                    latencyMs = result.latencyMs, recentLatencies = latencies, medianMs = median(latencies), lastError = "",
                    https = result.https ?: server.https,
                    exitIp = result.exitIp.ifEmpty { server.exitIp }, country = result.country.ifEmpty { server.country },
                    anonymity = if (result.anonymity != Anonymity.UNKNOWN) result.anonymity else server.anonymity,
                    status = if (result.latencyMs > 1000) ServerStatus.SLOW else ServerStatus.VERIFIED
                )
            }
            else -> {
                val spaced = server.failureStreak == 0 || result.at - server.checkedAt >= MIN_FAILURE_GAP_MS
                val streak = server.failureStreak + if (spaced) 1 else 0
                val first = if (server.firstFailureAt == 0L) result.at else server.firstFailureAt
                val dead = streak >= DEAD_FAILURES && result.at - first >= DEAD_SPAN_MS
                server.copy(
                    checkedAt = result.at, checks = server.checks + 1, failureStreak = streak, firstFailureAt = first,
                    aliveSince = 0, lastError = result.reason,
                    status = when {
                        dead -> ServerStatus.DEAD
                        server.successes > 0 && streak <= 1 -> ServerStatus.DEGRADED
                        else -> ServerStatus.TEMP_UNAVAILABLE
                    }
                )
            }
        }
        val status = if (updated.blocked) ServerStatus.BLOCKLISTED else updated.status
        val scored = updated.copy(status = status)
        return scored.copy(score = Rating.score(scored, result.at), nextCheckAt = result.at + RecheckSchedule.interval(scored, result.at))
    }

    fun median(values: List<Long>): Long {
        if (values.isEmpty()) return -1
        val sorted = values.sorted()
        return if (sorted.size % 2 == 1) sorted[sorted.size / 2] else (sorted[sorted.size / 2 - 1] + sorted[sorted.size / 2]) / 2
    }
}

/**
 * Score = SuccessRate×0.40 + Latency×0.20 + Stability×0.30 + HTTPS×0.10, все составляющие 0–100.
 * Стабильность учитывает разброс задержки, серию отказов, давность успеха и длительность работы.
 * При числе измерений меньше [CONFIDENT_CHECKS] результат пропорционально снижается.
 */
object Rating {
    const val CONFIDENT_CHECKS = 5

    fun latencyScore(ms: Long): Double = when {
        ms < 0 -> 0.0
        ms <= 200 -> 100.0
        ms >= 5000 -> 0.0
        else -> 100.0 * (5000 - ms) / 4800.0
    }

    fun stabilityScore(server: ServerRecord, now: Long): Double {
        if (server.successes == 0) return 0.0
        val values = server.recentLatencies
        val jitter = if (values.size < 2) 50.0 else {
            val mean = values.average()
            val deviation = sqrt(values.sumOf { (it - mean) * (it - mean) } / values.size)
            (100.0 - 100.0 * deviation / (mean + 1)).coerceIn(0.0, 100.0)
        }
        val age = now - server.successAt
        val freshness = (100.0 - 100.0 * age / (6 * 3_600_000.0)).coerceIn(0.0, 100.0)
        val uptime = if (server.aliveSince == 0L) 0.0 else (100.0 * (now - server.aliveSince) / 3_600_000.0).coerceIn(0.0, 100.0)
        val penalty = server.failureStreak * 25.0
        return (jitter * 0.5 + freshness * 0.3 + uptime * 0.2 - penalty).coerceIn(0.0, 100.0)
    }

    fun score(server: ServerRecord, now: Long = System.currentTimeMillis()): Int {
        if (server.checks == 0) return 0
        val raw = server.successRate * 0.40 + latencyScore(server.medianMs) * 0.20 +
            stabilityScore(server, now) * 0.30 + (if (server.https == true) 100.0 else 0.0) * 0.10
        val confidence = 0.5 + 0.5 * minOf(server.checks, CONFIDENT_CHECKS) / CONFIDENT_CHECKS
        return (raw * confidence).roundToInt().coerceIn(0, 100)
    }
}

object RecheckSchedule {
    private const val MIN = 60_000L
    fun interval(server: ServerRecord, now: Long = System.currentTimeMillis()): Long = when {
        server.status == ServerStatus.DEAD -> (60 * MIN * (1 + (server.failureStreak - StatusPolicy.DEAD_FAILURES).coerceIn(0, 5)))
        server.status == ServerStatus.TEMP_UNAVAILABLE -> 15 * MIN + (server.failureStreak.coerceAtMost(3)) * 5 * MIN
        server.reserve -> 3 * MIN
        server.status == ServerStatus.DEGRADED || server.status == ServerStatus.REACHABLE -> 5 * MIN
        else -> if (server.score >= 70) 15 * MIN else 7 * MIN
    }
}

/** Анонимность определяется только при известном исходном IP и доступном эхо-сервисе заголовков. */
object AnonymityClassifier {
    private val PROXY_HEADERS = listOf("via", "forwarded", "x-real-ip", "proxy-connection", "client-ip", "x-proxy-id", "x-proxy")

    fun classify(referenceIp: String, exitIp: String, echoedHeaders: Map<String, String>?): Anonymity {
        if (referenceIp.isBlank() || exitIp.isBlank()) return Anonymity.UNKNOWN
        if (containsIp(exitIp, referenceIp)) return Anonymity.TRANSPARENT
        if (echoedHeaders == null) return Anonymity.UNKNOWN
        if (echoedHeaders.values.any { containsIp(it, referenceIp) }) return Anonymity.TRANSPARENT
        val revealing = echoedHeaders.keys.map { it.lowercase() }.any { it in PROXY_HEADERS || it.startsWith("x-forwarded-") }
        return if (revealing) Anonymity.ANONYMOUS else Anonymity.ELITE
    }

    private fun containsIp(text: String, ip: String) =
        Regex("(?<![0-9a-fA-F.])" + Regex.escape(ip) + "(?![0-9a-fA-F.])", RegexOption.IGNORE_CASE).containsMatchIn(text)

    /** Повторные проверки должны совпадать; при расхождении берётся менее благоприятный уровень. */
    fun merge(previous: Anonymity, current: Anonymity): Anonymity = when {
        current == Anonymity.UNKNOWN -> previous
        previous == Anonymity.UNKNOWN -> current
        else -> if (previous.ordinal < current.ordinal) previous else current
    }
}
