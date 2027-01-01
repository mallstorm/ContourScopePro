package ms.contour.scope.ip

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import ms.contour.scope.IpMath
import ms.contour.scope.RipeStatClient
import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale

internal data class RipeSearchHit(val asn: String, val label: String, val orgHandle: String, val country: String)
internal data class RipeOrigin(val asn: String, val holder: String)
internal data class RipeRouting(
    val resource: String, val announced: Boolean, val holder: String, val origins: List<RipeOrigin>,
    val covering: Boolean, val measuredAt: String
)
internal data class RipeRegistration(
    val resource: String, val registry: String, val netName: String, val orgHandle: String, val orgName: String,
    val country: String, val status: String, val registered: String, val modified: String,
    val organizationCountry: String = "", val organizationType: String = "", val organizationModified: String = "",
    val organizationAddress: String = ""
)
internal data class RipePrefixes(val prefixes: List<String>, val ipv4: Int, val ipv6: Int, val measuredAt: String, val complete: Boolean)
internal data class RipeDetails(
    val resource: String, val fetchedAt: Long, val routing: RipeRouting?, val registration: RipeRegistration?,
    val prefixes: RipePrefixes?, val problems: List<String>
)

/** Only literal AS numbers and CIDRs may leave this feature; no host resolution or arbitrary URL input. */
internal object RipeResource {
    fun asn(value: String): String? {
        val raw = value.trim().uppercase(Locale.ROOT).removePrefix("AS")
        if (!raw.matches(Regex("[0-9]{1,10}"))) return null
        val number = raw.toLongOrNull()?.takeIf { it in 1..4294967295L } ?: return null
        return "AS$number"
    }
    private fun numericIp(s: String): Boolean {
        if (s.contains(':')) return s.length <= 45 && s.matches(Regex("[0-9a-fA-F:.]+")) &&
            runCatching { java.net.InetAddress.getByName(s).address.size == 16 }.getOrDefault(false)
        val parts = s.split('.')
        return parts.size == 4 && parts.all { it.matches(Regex("[0-9]{1,3}")) && (it.toIntOrNull() ?: 256) in 0..255 }
    }
    fun prefix(value: String): String? {
        val parts = value.trim().split('/')
        if (parts.size != 2 || !numericIp(parts[0])) return null
        val bits = IpMath.familyBits(parts[0])
        val length = parts[1].toIntOrNull()?.takeIf { it in 0..bits } ?: return null
        return runCatching { IpMath.cidrToRange(parts[0] + "/" + length).startIp() + "/" + length }.getOrNull()
    }
    fun normalize(value: String): String? = asn(value) ?: prefix(value)
    fun samePrefix(a: String, b: String): Boolean = prefix(a)?.let { it == prefix(b) } ?: false
    fun range(value: String): IpMath.Range? = runCatching {
        if (value.contains('/')) IpMath.cidrToRange(requireNotNull(prefix(value)))
        else {
            val p = value.split('-').map(String::trim)
            require(p.size in 1..2 && p.all(::numericIp))
            IpMath.parseRangeExpression(value)
        }
    }.getOrNull()
}

internal object RipeDetailsParser {
    fun data(root: JSONObject): JSONObject {
        require(root.optString("status") == "ok" && root.optInt("status_code", 0) == 200) { "RIPEstat не подтвердил ответ" }
        return requireNotNull(root.optJSONObject("data")) { "RIPEstat не вернул данные" }
    }
    private fun text(o: JSONObject, field: String): String = o.optString(field, "").takeUnless { it == "null" }.orEmpty().take(1000)
    private fun matches(resource: String, returned: String): Boolean = if (resource.startsWith("AS"))
        RipeResource.asn(returned) == resource else RipeResource.samePrefix(resource, returned)
    fun routing(resource: String, d: JSONObject): RipeRouting {
        val returned = text(d, "resource")
        val covering = d.optBoolean("is_less_specific", false)
        require(matches(resource, returned) || (!resource.startsWith("AS") && covering &&
            covers(returned, resource))) { "RIPEstat ответил для другой сети" }
        require(d.has("announced") && !d.isNull("announced")) { "Нет статуса маршрутизации" }
        val asns = d.optJSONArray("asns") ?: JSONArray()
        val origins = (0 until asns.length()).mapNotNull { i ->
            val o = asns.optJSONObject(i)
            val asn = RipeResource.asn(o?.optString("asn") ?: asns.optString(i)) ?: return@mapNotNull null
            RipeOrigin(asn, o?.let { text(it, "holder") }.orEmpty())
        }.distinctBy { it.asn }.take(40)
        val time = text(d, "query_time").ifBlank { text(d, "query_endtime") }
        require(time.isNotBlank()) { "Нет времени снимка RIPE RIS" }
        return RipeRouting(returned, d.getBoolean("announced"), text(d, "holder"), origins, covering, time)
    }
    private fun covers(outer: String, inner: String): Boolean {
        val a = RipeResource.range(outer) ?: return false
        val b = RipeResource.range(inner) ?: return false
        return a.bits == b.bits && a.start <= b.start && a.end >= b.end
    }
    private fun attrs(group: JSONArray): Map<String, List<String>> = (0 until group.length()).mapNotNull { i ->
        val o = group.optJSONObject(i) ?: return@mapNotNull null
        text(o, "key").lowercase(Locale.ROOT) to text(o, "value")
    }.groupBy({ it.first }, { it.second })
    fun registration(resource: String, d: JSONObject): RipeRegistration? {
        require(matches(resource, text(d, "resource"))) { "WHOIS ответил для другого ресурса" }
        val rows = d.optJSONArray("records") ?: throw IllegalArgumentException("Нет записей WHOIS")
        val candidates = (0 until rows.length()).mapNotNull { i ->
            val a = attrs(rows.optJSONArray(i) ?: return@mapNotNull null)
            fun get(vararg keys: String) = keys.firstNotNullOfOrNull { a[it]?.firstOrNull()?.takeIf(String::isNotBlank) }.orEmpty()
            val reg = if (resource.startsWith("AS")) get("aut-num", "asnumber") else get("inetnum", "inet6num", "netrange", "cidr")
            if (reg.isBlank()) return@mapNotNull null
            if (resource.startsWith("AS")) { if (RipeResource.asn(reg) != resource) return@mapNotNull null }
            else if (!covers(reg, resource)) return@mapNotNull null
            val org = get("org", "orgid", "organization")
            RipeRegistration(reg, get("source").ifBlank { d.optJSONArray("authorities")?.optString(0).orEmpty().uppercase(Locale.ROOT) },
                get("netname", "as-name"), org, get("org-name", "orgname"), get("country"),
                get("status"), get("created", "regdate"), get("last-modified", "updated"))
        }
        return if (resource.startsWith("AS")) candidates.firstOrNull() else candidates.minByOrNull {
            RipeResource.range(it.resource)?.let { r -> r.end.subtract(r.start) } ?: java.math.BigInteger.ONE.shiftLeft(128)
        }
    }
    fun organization(base: RipeRegistration, root: JSONObject): RipeRegistration {
        val objects = root.optJSONObject("objects")?.optJSONArray("object") ?: error("Нет записи организации")
        for (i in 0 until objects.length()) {
            val o = objects.optJSONObject(i) ?: continue
            if (o.optString("type") != "organisation") continue
            val rows = o.optJSONObject("attributes")?.optJSONArray("attribute") ?: continue
            val a = (0 until rows.length()).mapNotNull { n -> rows.optJSONObject(n)?.let { text(it,"name") to text(it,"value") } }
                .groupBy({ it.first }, { it.second })
            fun get(key: String) = a[key]?.firstOrNull().orEmpty()
            if (get("organisation") != base.orgHandle || get("source") != "RIPE") continue
            val name = get("org-name")
            // Avoid personal-address/contact records. Show office address only for clearly named legal entities.
            val corporate = Regex("(?i)\\b(LLC|LTD|LIMITED|PLC|GMBH|INC|LLP|JSC|ООО|ТОВ)\\b").containsMatchIn(name)
            return base.copy(orgName = name.ifBlank { base.orgName }, organizationCountry = get("country"),
                organizationType = get("org-type"), organizationModified = get("last-modified"),
                organizationAddress = if (corporate) a["address"].orEmpty().joinToString(", ").take(500) else "")
        }
        error("Не подтверждена запись организации")
    }
    fun search(root: JSONObject, expectedOrg: String? = null): List<RipeSearchHit> {
        val objects = root.optJSONObject("objects")?.optJSONArray("object") ?: return emptyList()
        return (0 until objects.length()).mapNotNull { i ->
            val o = objects.optJSONObject(i) ?: return@mapNotNull null
            val rows = o.optJSONObject("attributes")?.optJSONArray("attribute") ?: return@mapNotNull null
            val a = (0 until rows.length()).mapNotNull { n -> rows.optJSONObject(n)?.let { text(it,"name") to text(it,"value") } }
                .groupBy({ it.first }, { it.second })
            fun get(key: String) = a[key]?.firstOrNull().orEmpty()
            if (get("source") != "RIPE") return@mapNotNull null
            when (o.optString("type")) {
                "aut-num" -> {
                    val asn = RipeResource.asn(get("aut-num")) ?: return@mapNotNull null
                    if (expectedOrg != null && expectedOrg !in a["org"].orEmpty()) return@mapNotNull null
                    RipeSearchHit(asn, get("as-name").ifBlank { asn }, get("org"), get("country"))
                }
                "organisation" -> {
                    val org = get("organisation").takeIf { it.matches(Regex("ORG-[A-Z0-9-]{1,60}-RIPE")) } ?: return@mapNotNull null
                    if (expectedOrg != null) return@mapNotNull null
                    RipeSearchHit("", get("org-name").ifBlank { org }, org, get("country"))
                }
                else -> null
            }
        }.distinctBy { if (it.asn.isNotBlank()) it.asn else it.orgHandle }.take(30)
    }
    fun prefixes(resource: String, d: JSONObject): RipePrefixes {
        require(matches(resource, text(d, "resource"))) { "Список префиксов другого ASN" }
        val time = text(d, "query_endtime").ifBlank { text(d, "latest_time") }
        require(time.isNotBlank()) { "Нет времени списка маршрутов" }
        val list = d.optJSONArray("prefixes") ?: throw IllegalArgumentException("Нет списка префиксов")
        val current = LinkedHashMap<String, String>()
        var complete = true
        for (i in 0 until list.length()) {
            val row = list.optJSONObject(i)
            if (row == null) { complete = false; continue }
            val p = RipeResource.prefix(row.optString("prefix"))
            if (p == null) { complete = false; continue }
            val timelines = row.optJSONArray("timelines")
            if (timelines == null) { complete = false; continue }
            var visible = false
            for (n in 0 until timelines.length()) {
                val t = timelines.optJSONObject(n) ?: continue
                val start = t.optString("starttime"); val end = t.optString("endtime")
                if (start.isBlank() || end.isBlank()) { complete = false; continue }
                if (start <= time && end >= time) visible = true
            }
            if (visible) current.putIfAbsent(p, row.optString("prefix"))
        }
        return RipePrefixes(current.values.take(5000), current.keys.count { ':' !in it }, current.keys.count { ':' in it },
            time, complete && current.size <= 5000)
    }
}

/** On-demand, bounded public registry queries. Independent sections can fail separately. */
internal class RipeDetailsRepository(
    private val endpoint: (String, String) -> JSONObject = RipeStatClient::detailEndpoint,
    private val organization: (String) -> JSONObject = RipeStatClient::detailOrganization,
    private val clock: () -> Long = System::currentTimeMillis
) {
    private val gate = Semaphore(3)
    private val cache = object : LinkedHashMap<String, RipeDetails>(16, .75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, RipeDetails>) = size > 64
    }
    suspend fun load(input: String, refresh: Boolean = false): RipeDetails = coroutineScope {
        val resource = requireNotNull(RipeResource.normalize(input)) { "Введите номер AS или IP-префикс" }
        if (!refresh) synchronized(cache) { cache[resource]?.takeIf { clock() - it.fetchedAt in 0..15*60_000L } }?.let { return@coroutineScope it }
        val problems = java.util.Collections.synchronizedList(mutableListOf<String>())
        suspend fun <T> query(label: String, work: () -> T): T? = try { gate.withPermit { runInterruptible(Dispatchers.IO) { work() } } }
            catch (e: CancellationException) { throw e } catch (_: Exception) { problems += label; null }
        val asQuery = resource.startsWith("AS")
        val bgp = async { query("Маршрутизация RIPE RIS недоступна") {
            RipeDetailsParser.routing(resource, RipeDetailsParser.data(endpoint(if (asQuery) "as-overview" else "prefix-overview", resource))) } }
        val whois = async {
            val base = query("Регистрационные данные WHOIS недоступны") {
                RipeDetailsParser.registration(resource, RipeDetailsParser.data(endpoint("whois", resource)))
            }
            if (base != null && base.registry.equals("RIPE", true) && base.orgHandle.matches(Regex("ORG-[A-Z0-9-]{1,60}-RIPE"))) {
                query("Подробности организации RIPE недоступны") { RipeDetailsParser.organization(base, organization(base.orgHandle)) } ?: base
            } else base
        }
        val prefixes = if (asQuery) async { query("Список анонсов RIPE RIS недоступен") {
            RipeDetailsParser.prefixes(resource, RipeDetailsParser.data(endpoint("announced-prefixes", resource))) } } else null
        val route = bgp.await(); val registration = whois.await(); val announced = prefixes?.await()
        val result = RipeDetails(resource, clock(), route, registration, announced, problems.toList())
        if (result.problems.isEmpty()) synchronized(cache) { cache[resource] = result }
        result
    }
}

internal fun localRipeAgreement(localAsn: String, routing: RipeRouting?): String {
    val local = RipeResource.asn(localAsn) ?: return ""
    if (routing == null || !routing.announced || routing.origins.isEmpty()) return "Сверка ASN не подтверждена"
    val label = if (routing.covering) "покрывающем маршруте" else "анонсе RIPE RIS"
    return if (routing.origins.any { it.asn == local }) "ASN DB-IP присутствует в $label"
    else "ASN DB-IP отличается от BGP в $label"
}
