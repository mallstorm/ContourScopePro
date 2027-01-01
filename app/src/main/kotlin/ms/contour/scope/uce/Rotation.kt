package ms.contour.scope.uce

enum class UceMode(val title: String) { SCANNER("Сканер"), PROXY("Локальный прокси"), VPN("VPN") }

enum class RotationMode(val title: String) {
    MANUAL("Вручную"), AUTO_BEST("Лучший"), FAILOVER("Замена при отказе"), TIMED("По таймеру")
}

/** Ограничения страны, протокола и избранного сочетаются с любым режимом. */
data class SelectionRules(
    val country: String = "", val protocol: Protocol? = null, val favoritesOnly: Boolean = false,
    val maxLatencyMs: Long = 0, val requireHttps: Boolean = true, val minScore: Int = 0, val minAnonymity: Anonymity = Anonymity.UNKNOWN
) {
    fun accepts(s: ServerRecord, mode: UceMode): Boolean =
        !s.blocked && s.status.working &&
            (mode != UceMode.VPN || vpnCapable(s)) &&
            (country.isEmpty() || s.country.equals(country, true)) &&
            (protocol == null || s.protocol == protocol) &&
            (!favoritesOnly || s.favorite) &&
            (maxLatencyMs <= 0 || (s.latencyMs in 0..maxLatencyMs)) &&
            (!requireHttps || s.https == true) &&
            s.score >= minScore &&
            (minAnonymity == Anonymity.UNKNOWN || s.anonymity.ordinal >= minAnonymity.ordinal)

    companion object {
        /** Какие протоколы реально умеет поднимать VPN-режим: Xray-цепочка и отдельный runtime sing-box. */
        fun vpnCapable(s: ServerRecord) = s.protocol != Protocol.WARP_MASQUE && (s.protocol.engine != Engine.NATIVE || s.protocol.classic)

        /** Протоколы, которые Xray сам не поднимает: для них VPN идёт через локальный ретранслятор. */
        fun needsRelay(protocol: Protocol) = protocol == Protocol.HTTPS || protocol == Protocol.SOCKS4 || protocol == Protocol.SOCKS4A
    }
}

object ReservePool {
    const val DEFAULT_SIZE = 10
    fun size(requested: Int) = requested.coerceIn(3, 30)

    fun build(candidates: List<ServerRecord>, rules: SelectionRules, mode: UceMode, size: Int, activeId: Long = 0): List<ServerRecord> =
        candidates.asSequence().filter { it.id != activeId && rules.accepts(it, mode) }
            .sortedWith(compareByDescending<ServerRecord> { it.score }.thenBy { if (it.latencyMs < 0) Long.MAX_VALUE else it.latencyMs }.thenBy { it.id })
            .take(size(size)).toList()
}

/** Защита от бесконечных переключений: окно с лимитом и растущая пауза после отказов подряд. */
class SwitchLimiter(
    private val maxPerWindow: Int = 6, private val windowMs: Long = 10 * 60_000L,
    private val baseDelayMs: Long = 5_000, private val maxDelayMs: Long = 5 * 60_000L,
    private val clock: () -> Long = System::currentTimeMillis
) {
    private val times = ArrayDeque<Long>()
    private var failures = 0
    private var lastAttempt = 0L

    /** 0 — можно переключаться; иначе сколько миллисекунд подождать. */
    @Synchronized fun waitMs(): Long {
        val now = clock()
        while (times.isNotEmpty() && now - times.first() > windowMs) times.removeFirst()
        if (times.size >= maxPerWindow) return times.first() + windowMs - now + 1
        if (failures == 0) return 0
        val pause = minOf(maxDelayMs, baseDelayMs shl (failures - 1).coerceAtMost(6))
        return (lastAttempt + pause - now).coerceAtLeast(0)
    }

    @Synchronized fun attempt() { lastAttempt = clock(); times.addLast(lastAttempt) }
    @Synchronized fun success() { failures = 0 }
    @Synchronized fun failure() { failures++ }
    @Synchronized fun reset() { times.clear(); failures = 0 }
}
