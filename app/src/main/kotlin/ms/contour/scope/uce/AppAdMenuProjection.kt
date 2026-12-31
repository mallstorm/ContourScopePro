package ms.contour.scope.uce

/** Immutable rendered rows, computed once per observation/rule snapshot, never per checkbox/frame. */
internal data class AdMenuRow(
    val host: String, val count: Int, val kind: AdDomains.Kind?, val essential: Boolean, val ip: Boolean
)
internal data class AppAdMenuProjection(
    val scope: AppAdScope?, val rules: List<String>, val observed: Int, val matching: Int,
    val suspects: List<AdMenuRow>, val others: List<AdMenuRow>, val addresses: List<AdMenuRow>
) {
    val selectable: Set<String> = (suspects + others + addresses).filterNot { it.essential }.map { it.host }.toSet()
    val addressSet: Set<String> = addresses.map { it.host }.toSet()

    companion object {
        fun empty(scope: AppAdScope? = null, rules: List<String> = emptyList()) =
            AppAdMenuProjection(scope, rules, 0, 0, emptyList(), emptyList(), emptyList())

        fun build(scope: AppAdScope?, rules: List<String>, seen: List<AppDomains.Seen>): AppAdMenuProjection {
            val matcher = rules.filterNot(ProxyClient::isIpLiteral).toHashSet()
            val exact = rules.toHashSet()
            val suspects = ArrayList<AdMenuRow>()
            val others = ArrayList<AdMenuRow>()
            val addresses = ArrayList<AdMenuRow>()
            var matching = 0
            seen.forEach { evidence ->
                val host = evidence.host
                if (host in exact || AdDomains.inside(host, matcher)) { matching++; return@forEach }
                val ip = ProxyClient.isIpLiteral(host)
                val kind = if (ip) null else AdDomains.classify(host)
                val row = AdMenuRow(host, evidence.count, kind, !ip && AdDomains.essential(host), ip)
                when {
                    ip -> addresses += row
                    kind != null -> suspects += row
                    else -> others += row
                }
            }
            return AppAdMenuProjection(scope, rules, seen.size, matching, suspects, others, addresses)
        }
    }
}
