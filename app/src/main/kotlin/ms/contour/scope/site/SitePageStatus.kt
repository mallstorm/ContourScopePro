package ms.contour.scope.site

/** Classify the final HTTP response separately from mere network reachability. */
internal enum class SitePageStatus(val label: String, val available: Boolean = false) {
    SUCCESS("Страница доступна", true),
    REDIRECT("Перенаправление не завершилось"),
    ACCESS_DENIED("Страница требует вход или доступ закрыт"),
    NOT_FOUND("Страница не найдена"),
    RATE_LIMITED("Сервер ограничил частоту запросов"),
    CLIENT_ERROR("Сервер ответил ошибкой запроса"),
    SERVER_ERROR("Сервер ответил внутренней ошибкой"),
    UNEXPECTED_CODE("Код ответа не совпал с ожидаемым"),
    MARKER_NOT_FOUND("Метка не найдена в полученном теле ответа"),
    NO_CONTENT("Не удалось получить тело ответа для проверки метки"),
    NO_HTTP("Нет конечного HTTP-ответа");

    companion object {
        fun from(code: Int): SitePageStatus = when (code) {
            in 200..299 -> SUCCESS
            in 300..399 -> REDIRECT
            401, 403 -> ACCESS_DENIED
            404, 410 -> NOT_FOUND
            429 -> RATE_LIMITED
            in 400..499 -> CLIENT_ERROR
            in 500..599 -> SERVER_ERROR
            else -> NO_HTTP
        }
    }
}

/** Match a literal substring in the received response body, not in a rendered DOM. */
internal data class SiteMonitorRule(val expectedCode: Int? = null, val marker: String = "") {
    fun evaluate(code: Int, body: String, bodyRead: Boolean): SitePageStatus {
        val standard = SitePageStatus.from(code)
        if (!standard.available) return standard
        if (expectedCode != null && code != expectedCode) return SitePageStatus.UNEXPECTED_CODE
        if (marker.isEmpty()) return standard
        if (!bodyRead) return SitePageStatus.NO_CONTENT
        return if (body.contains(marker)) standard else SitePageStatus.MARKER_NOT_FOUND
    }

    companion object {
        const val MAX_MARKER_LENGTH = 160

        fun parse(codeInput: String, markerInput: String): SiteMonitorRule? {
            val text = codeInput.trim()
            val code = if (text.isEmpty()) null else
                text.takeIf { it.length == 3 && it.all { c -> c in '0'..'9' } }
                    ?.toIntOrNull()?.takeIf { it in 200..299 } ?: return null
            val marker = markerInput.trim()
            if (marker.length > MAX_MARKER_LENGTH || marker.any(Char::isISOControl)) return null
            return SiteMonitorRule(code, marker)
        }
    }
}
