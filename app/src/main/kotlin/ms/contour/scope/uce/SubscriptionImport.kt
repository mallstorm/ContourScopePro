package ms.contour.scope.uce

import java.net.URI

/**
 * Ссылка на подписку в поле ввода: одна строка http(s)://хост/путь или с параметрами.
 * Адрес вида http://host:port без пути остаётся обычным HTTP-прокси.
 */
object SubscriptionImport {
    const val MAX_PROFILES = 500

    fun urlOf(text: String): String? {
        val value = text.trim()
        if (value.isEmpty() || value.any { it.isWhitespace() } || value.length > 2048) return null
        val uri = runCatching { URI(value) }.getOrNull() ?: return null
        val scheme = uri.scheme?.lowercase()
        if ((scheme != "https" && scheme != "http") || uri.host.isNullOrBlank()) return null
        val path = uri.rawPath.orEmpty()
        return if (path.length > 1 || !uri.rawQuery.isNullOrEmpty()) value else null
    }

    fun isSubscription(text: String) = urlOf(text) != null

    private val errorNames = setOf("ошибка импорта ключа", "ошибка при импорте ключа", "ошибка импорта подписки",
        "ошибка подписки", "подписка истекла", "срок действия подписки истек", "key import error", "subscription expired", "expired subscription")

    /** Some panels return a syntactically valid but unusable VLESS profile carrying an error caption. */
    fun isErrorProfile(server: ServerRecord): Boolean {
        val name = server.name.lowercase(java.util.Locale.ROOT).replace('ё', 'е')
            .replace(Regex("[_\\-]+"), " ").replace(Regex("\\s+"), " ").trim().trimEnd('.', '!', ':')
        return name in errorNames
    }

    internal data class Parsed(val profiles: List<ServerRecord>, val rejected: Int)

    internal fun parseProfiles(body: String, fallback: Protocol?, limit: Int = MAX_PROFILES): Parsed {
        var rejected = 0
        val unique = LinkedHashMap<String, ServerRecord>()
        for (link in LinkParser.extract(body, fallback)) {
            val parsed = LinkParser.parse(link, "import", true) ?: continue
            if (isErrorProfile(parsed)) { rejected++; continue }
            unique.putIfAbsent(parsed.fingerprint, parsed)
            if (unique.size >= limit) break
        }
        return Parsed(unique.values.toList(), rejected)
    }

    /**
     * A 200 response or a matching URI is insufficient: require an actual non-placeholder
     * profile before accepting it. Retry once using the already supported v2rayNG client identity.
     */
    internal fun load(url: String, fallback: Protocol?, fetch: (String, String) -> SourceFetcher.Result): List<ServerRecord> {
        val address = url.substringBefore('#')
        var error = ""
        var rejected = 0
        for (agent in listOf("ContourScope-UCE/1", "v2rayNG/1.8.29")) {
            val response = fetch(address, agent)
            if (response.error.isNotEmpty()) { error = response.error; continue }
            val decoded = parseProfiles(response.body, fallback)
            rejected += decoded.rejected
            if (decoded.profiles.isNotEmpty()) return decoded.profiles
        }
        require(rejected == 0) { "Источник подписки вернул «Ошибка импорта ключа» вместо рабочего списка. Проверьте ссылку и состояние подписки." }
        require(error.isBlank()) { failure(error) }
        throw IllegalArgumentException("Подписка загружена, но действительных профилей не распознано")
    }

    /** Описание ошибки без адреса: в нём может быть токен подписки. */
    fun failure(error: String) = "Подписка не загружена: ${error.replace(Regex("(?i)https?://\\S+"), "[адрес скрыт]").ifBlank { "пустой ответ" }}"
}
