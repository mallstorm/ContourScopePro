package ms.contour.scope.uce

import org.json.JSONArray
import org.json.JSONObject

enum class TargetCategory(val title: String) {
    CONNECTIVITY("Доступность интернета"), HTTP("HTTP"), HTTPS("HTTPS"), EXIT_IP("Выходной IP"), HEADERS("HTTP-заголовки"), DNS("DNS"), GEO("Геолокация")
}

data class TestTarget(
    val id: String, val category: TargetCategory, val url: String, val expectCode: Int = 200,
    val builtIn: Boolean = true, val enabled: Boolean = true,
    /** Минимальный интервал между обращениями к ресурсу. */
    val minIntervalMs: Long = 50
)

/** Несколько независимых ресурсов на категорию, ограничение частоты и временное исключение недоступных. */
class TargetManager(
    private val custom: () -> List<TestTarget> = { emptyList() },
    private val disabled: () -> Set<String> = { emptySet() },
    private val clock: () -> Long = System::currentTimeMillis
) {
    private class Health { var failures = 0; var excludedUntil = 0L; var lastUsed = 0L; var cursor = 0 }
    private val health = HashMap<String, Health>()
    private var turn = 0

    fun all(): List<TestTarget> { val off = disabled(); return (BUILT_IN + custom()).map { if (it.id in off) it.copy(enabled = false) else it } }

    /** Доступные ресурсы категории по очереди; временно исключённые идут только когда других нет. */
    @Synchronized fun pick(category: TargetCategory, count: Int = 2): List<TestTarget> {
        val now = clock()
        val enabled = all().filter { it.category == category && it.enabled }
        if (enabled.isEmpty()) return emptyList()
        val healthy = enabled.filter { (health[it.id]?.excludedUntil ?: 0) <= now }.ifEmpty { enabled }
        val start = turn++ and Int.MAX_VALUE
        return List(minOf(count, healthy.size)) { healthy[(start + it) % healthy.size] }
    }

    /** Возвращает, сколько миллисекунд подождать перед обращением, и резервирует слот. */
    @Synchronized fun reserve(target: TestTarget): Long {
        val state = health.getOrPut(target.id) { Health() }
        val now = clock()
        val slot = maxOf(now, state.lastUsed + target.minIntervalMs)
        state.lastUsed = slot
        return slot - now
    }

    /** Вызывается только по прямой проверке ресурса (без прокси), чтобы плохие прокси не «ломали» ресурс. */
    @Synchronized fun reportDirect(target: TestTarget, ok: Boolean) {
        val state = health.getOrPut(target.id) { Health() }
        if (ok) { state.failures = 0; state.excludedUntil = 0 }
        else { state.failures++; if (state.failures >= 2) state.excludedUntil = clock() + 10 * 60_000L }
    }

    @Synchronized fun excluded(): List<TestTarget> = all().filter { (health[it.id]?.excludedUntil ?: 0) > clock() }

    companion object {
        val BUILT_IN = listOf(
            TestTarget("c-gstatic", TargetCategory.CONNECTIVITY, "https://www.gstatic.com/generate_204", 204),
            TestTarget("c-cloudflare", TargetCategory.CONNECTIVITY, "https://cp.cloudflare.com/generate_204", 204),
            TestTarget("s-gstatic", TargetCategory.HTTPS, "https://www.gstatic.com/generate_204", 204),
            TestTarget("s-cloudflare", TargetCategory.HTTPS, "https://cp.cloudflare.com/generate_204", 204),
            TestTarget("h-gstatic", TargetCategory.HTTP, "http://connectivitycheck.gstatic.com/generate_204", 204),
            // Адрес Cloudflare здесь не годится: сервер Cloudflare на порту 80 сам отвечает на такой запрос и выдал бы себя за прокси.
            TestTarget("h-google", TargetCategory.HTTP, "http://www.google.com/generate_204", 204),
            TestTarget("ip-countryis", TargetCategory.EXIT_IP, "https://api.country.is/", minIntervalMs = 150),
            TestTarget("ip-ipify", TargetCategory.EXIT_IP, "https://api.ipify.org/?format=json", minIntervalMs = 150),
            TestTarget("ip-cftrace", TargetCategory.EXIT_IP, "https://www.cloudflare.com/cdn-cgi/trace", minIntervalMs = 150),
            TestTarget("hd-httpbin", TargetCategory.HEADERS, "http://httpbin.org/headers", minIntervalMs = 200),
            TestTarget("hd-postman", TargetCategory.HEADERS, "http://postman-echo.com/headers", minIntervalMs = 200),
            TestTarget("dns-google", TargetCategory.DNS, "https://dns.google/resolve?name=example.com&type=A"),
            TestTarget("geo-countryis", TargetCategory.GEO, "https://api.country.is/", minIntervalMs = 150),
            TestTarget("geo-cftrace", TargetCategory.GEO, "https://www.cloudflare.com/cdn-cgi/trace", minIntervalMs = 150)
        )

        fun toJson(targets: List<TestTarget>) = JSONArray().also { a ->
            targets.forEach { a.put(JSONObject().put("id", it.id).put("category", it.category.name).put("url", it.url).put("code", it.expectCode)) }
        }.toString()

        fun fromJson(text: String?): List<TestTarget> = runCatching {
            val a = JSONArray(text ?: "[]")
            (0 until a.length()).map { a.getJSONObject(it) }.map {
                TestTarget(it.getString("id"), TargetCategory.valueOf(it.getString("category")), it.getString("url"), it.optInt("code", 200), builtIn = false)
            }
        }.getOrDefault(emptyList())

        /** IP и (если есть) страна из ответа любого из поддерживаемых сервисов. */
        fun parseExit(body: String): Pair<String, String>? {
            val text = body.trim()
            var ip = ""; var country = ""
            if (text.startsWith("{")) runCatching { JSONObject(text) }.getOrNull()?.let { ip = it.optString("ip"); country = it.optString("country") }
            else {
                ip = Regex("(?m)^ip=(\\S+)").find(text)?.groupValues?.get(1).orEmpty()
                country = Regex("(?m)^loc=([A-Z]{2})").find(text)?.groupValues?.get(1).orEmpty()
            }
            if (!ProxyClient.isIpLiteral(ip) || !ip.all { it.isDigit() || it.lowercaseChar() in 'a'..'f' || it == '.' || it == ':' }) return null
            return ip to country.uppercase().takeIf { Regex("[A-Z]{2}").matches(it) }.orEmpty()
        }

        fun parseHeaders(body: String): Map<String, String>? = runCatching {
            val headers = JSONObject(body).getJSONObject("headers")
            headers.keys().asSequence().associate { it.lowercase() to headers.optString(it) }
        }.getOrNull()
    }
}

/** Причина массового отказа. Пока вина серверов не доказана, их статистика не меняется. */
enum class MassFailureCause(val title: String) {
    NO_INTERNET("Нет подключения к интернету"), DNS("Не работает DNS"), FOREIGN_VPN("Проверка идёт через активный VPN"),
    TARGETS_DOWN("Недоступны тестовые ресурсы"), RATE_LIMIT("Тестовые ресурсы ограничили частоту запросов"),
    ROUTING("Проблема маршрутизации"), SERVERS("Контрольные ресурсы доступны — недоступны сами серверы")
}

data class NetworkProbe(val hasNetwork: Boolean, val dnsWorks: Boolean, val vpnActive: Boolean, val directCodes: List<Pair<Int, Int>>)

object MassFailureAnalyzer {
    /** [directCodes] — пары «полученный код, ожидаемый» прямых запросов; код 0 означает отсутствие ответа. */
    fun analyze(probe: NetworkProbe): MassFailureCause = when {
        !probe.hasNetwork -> MassFailureCause.NO_INTERNET
        !probe.dnsWorks -> MassFailureCause.DNS
        probe.directCodes.any { it.first == 429 } -> MassFailureCause.RATE_LIMIT
        probe.directCodes.isNotEmpty() && probe.directCodes.all { it.first == it.second } ->
            if (probe.vpnActive) MassFailureCause.FOREIGN_VPN else MassFailureCause.SERVERS
        probe.directCodes.any { it.first > 0 } -> MassFailureCause.TARGETS_DOWN
        else -> MassFailureCause.ROUTING
    }

    fun serversAtFault(cause: MassFailureCause) = cause == MassFailureCause.SERVERS
}

/**
 * Страж ложных Dead: при длинной серии отказов останавливает зачёт неудач до выяснения причины.
 * Пока причина не «виноваты серверы», отказы превращаются в INCONCLUSIVE.
 */
class FailureGuard(private val threshold: Int = 40, private val ttlMs: Long = 60_000, private val clock: () -> Long = System::currentTimeMillis,
                   private val probe: () -> MassFailureCause) {
    private var streak = 0
    private var cause: MassFailureCause? = null
    private var checkedAt = 0L
    private var stamp: String? = null
    private var thresholdChecked = false

    private fun refresh(): MassFailureCause {
        val found = try { probe() } catch (e: kotlinx.coroutines.CancellationException) { throw e }
            catch (_: Exception) { MassFailureCause.ROUTING }
        cause = found; checkedAt = clock()
        return found
    }

    /** Проверяем реальный путь до первого задания и при его изменении. */
    @Synchronized fun prepare(networkStamp: String): MassFailureCause {
        if (stamp != networkStamp || cause == null) {
            stamp = networkStamp; streak = 0; thresholdChecked = false
            return refresh()
        }
        return cause!!
    }

    @Synchronized fun filter(result: CheckResult, networkStamp: String? = null): CheckResult {
        val changed = networkStamp != null && stamp != null && stamp != networkStamp
        if (networkStamp != null && (stamp != networkStamp || cause == null)) prepare(networkStamp)
        if (result.quarantine) return result
        // Результат с предыдущего маршрута не должен портить статистику нового.
        if (changed) return result.copy(outcome = Outcome.INCONCLUSIVE, reason = "Сеть изменилась во время проверки")
        if (result.outcome == Outcome.SUCCESS) { streak = 0; thresholdChecked = false; return result }
        if (result.outcome != Outcome.FAILURE) return result
        streak++
        if ((cause != null && clock() - checkedAt >= ttlMs) ||
            (streak >= threshold && !thresholdChecked)) {
            refresh(); if (streak >= threshold) thresholdChecked = true
        }
        val found = cause ?: return result
        return if (MassFailureAnalyzer.serversAtFault(found)) result else result.copy(outcome = Outcome.INCONCLUSIVE, reason = found.title)
    }

    @get:Synchronized val lastCause: MassFailureCause? get() = cause
}
