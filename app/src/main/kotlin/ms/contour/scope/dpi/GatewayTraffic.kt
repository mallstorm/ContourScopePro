package ms.contour.scope.dpi

import java.util.Locale

/** Process-local cumulative forwarded payload; no app UID is exposed by SOCKS5. */
data class GatewaySample(val up: Long, val down: Long, val at: Long) {
    companion object {
        fun parse(line: String, at: Long): GatewaySample? {
            val fields = line.split(' ')
            if (fields.size != 3 || fields[0] != "CONTOUR_TRAFFIC_V1") return null
            val up = fields[1].toLongOrNull()?.takeIf { it >= 0 } ?: return null
            val down = fields[2].toLongOrNull()?.takeIf { it >= 0 } ?: return null
            return GatewaySample(up, down, at)
        }
    }
}

data class GatewayTraffic(val up: Long, val down: Long, val upRate: Long, val downRate: Long) {
    val active get() = upRate > 0 || downRate > 0
    fun totals() = "↓ ${trafficBytes(down)} · ↑ ${trafficBytes(up)}"
    fun rates() = "↓ ${trafficBytes(downRate)}/с · ↑ ${trafficBytes(upRate)}/с"
}

internal class GatewayMeter {
    private var epoch = -1L
    private var previous: GatewaySample? = null
    private var last: GatewayTraffic? = null
    fun update(epoch: Long, sample: GatewaySample?, now: Long): GatewayTraffic? {
        if (this.epoch != epoch) { this.epoch = epoch; previous = null; last = null }
        if (sample == null || now - sample.at !in 0..3500) { previous = null; last = null; return null }
        val old = previous
        if (old != null && sample.at == old.at && sample == old) return last
        previous = sample
        val dt = if (old != null && sample.up >= old.up && sample.down >= old.down) sample.at - old.at else 0
        fun rate(delta: Long): Long = if (dt > 0 && delta >= 0) (delta.toDouble() * 1000 / dt).toLong() else 0
        return GatewayTraffic(sample.up, sample.down, if (old == null) 0 else rate(sample.up - old.up),
            if (old == null) 0 else rate(sample.down - old.down)).also { last = it }
    }
}

fun trafficBytes(bytes: Long): String = when {
    bytes >= 1024L * 1024 * 1024 -> String.format(Locale.ROOT, "%.1f ГБ", bytes / (1024.0 * 1024 * 1024))
    bytes >= 1024L * 1024 -> String.format(Locale.ROOT, "%.1f МБ", bytes / (1024.0 * 1024))
    bytes >= 1024 -> String.format(Locale.ROOT, "%.1f КБ", bytes / 1024.0)
    else -> "$bytes Б"
}

fun gatewayBriefFor(state: DpiState) = state.gatewayBrief()

fun DpiState.gatewayBrief(): String = if (phase != DpiPhase.RUNNING) message else
    "$port · " + (gatewayTraffic?.totals() ?: "ожидание счётчиков")
