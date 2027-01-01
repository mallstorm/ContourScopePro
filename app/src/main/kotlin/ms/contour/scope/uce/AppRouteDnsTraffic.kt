package ms.contour.scope.uce

import ms.contour.scope.dpi.trafficBytes

data class DnsTransfer(val up: Long = 0, val down: Long = 0, val active: Boolean = false) {
    fun label() = "↓ ${trafficBytes(down)} · ↑ ${trafficBytes(up)}"
    fun add(delta: Pair<Long, Long>): DnsTransfer {
        val (sent, received) = delta
        if (sent < 0 || received < 0) return copy(active = false)
        return DnsTransfer(up + sent.coerceAtMost(Long.MAX_VALUE - up),
            down + received.coerceAtMost(Long.MAX_VALUE - down), sent > 0 || received > 0)
    }
}

internal object AppRouteDnsTraffic {
    fun read(providers: List<AppSmartDnsRuntime>, query: (String, String) -> Long): Map<String, Pair<Long, Long>> =
        providers.mapIndexed { i, provider ->
            val tag = AppRouteConfig.smartDnsExitTag(i)
            provider.policy.providerId to (query(tag, "uplink") to query(tag, "downlink"))
        }.toMap()

    fun merge(old: Map<String, DnsTransfer>, samples: Map<String, Pair<Long, Long>>): Map<String, DnsTransfer> =
        samples.mapValues { (id, delta) -> (old[id] ?: DnsTransfer()).add(delta) }
}
