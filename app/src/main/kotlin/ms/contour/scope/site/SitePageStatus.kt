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
