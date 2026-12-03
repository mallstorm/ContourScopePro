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

    /** Описание ошибки без адреса: в нём может быть токен подписки. */
    fun failure(error: String) = "Подписка не загружена: ${error.ifBlank { "пустой ответ" }}"
}
