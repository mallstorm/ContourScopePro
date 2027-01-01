package ms.contour.scope.uce

enum class AppRoutesPhase(val title: String) { OFF("Выключено"), STARTING("Запускается"), ON("Работает"), BLOCKED("Сеть приложений закрыта"), ERROR("Ошибка") }

/** Состояние сервера, которым карточка пользуется сейчас. ok = null — ещё не проверен. */
data class CardHealth(val serverId: Long, val ok: Boolean? = null, val text: String = "", val checkedAt: Long = 0)

/** Запись сессий туннеля карточек. */
data class AppRecording(val active: Boolean = false, val written: Long = 0, val bytes: Long = 0)

data class AppTraffic(val connections: Int = 0, val up: Long = 0, val down: Long = 0)

data class AppRoutesState(
    val phase: AppRoutesPhase = AppRoutesPhase.OFF,
    val message: String = "",
    val traffic: Map<String, AppTraffic> = emptyMap(),
    /** Соединения, приложение которых Android не назвал: они блокируются. */
    val unknown: Int = 0,
    /** Карточки, с которыми запущен туннель: по ним видно, есть ли неприменённые изменения. */
    val applied: String = "",
    /** Сервер каждой карточки и результат его последней проверки внутри туннеля. */
    val health: Map<String, CardHealth> = emptyMap(),
    /** IP телефона без туннеля: «Контур» в этот VPN не входит. */
    val directIp: String = "",
    val recording: AppRecording = AppRecording(),
    /** Пакеты идут через перехватчик: можно записывать и наблюдать TLS. */
    val tapped: Boolean = false,
    /** Отпечаток «своих адресов» и DNS, с которыми запущен туннель. */
    val settings: String = "",
    /** Состояние серверов для сайтов-исключений по приложениям. */
    val siteHealth: Map<String, CardHealth> = emptyMap(),
    /** Рабочий сервер из любой страны для карточки, которой замены нет: применяется только по кнопке. */
    val suggest: Map<String, Long> = emptyMap(),
    val applying: Boolean = false,
    /** Current measured stage while applying; never a health confirmation. */
    val applyStage: String = "",
    /** Only the actual DoH outbound, shared by all matching domains. */
    val dnsTraffic: Map<String, DnsTransfer> = emptyMap(),
    val warpTraffic: Map<String, DnsTransfer> = emptyMap()
)

/** An unfinished fingerprint is neither a confirmed change nor a confirmed applied value. */
internal object AppRoutePresentation {
    fun hasChanges(encoded: String?, applied: String, settings: String, signature: String?): Boolean =
        (encoded != null && encoded != applied) ||
            (settings.isNotEmpty() && !signature.isNullOrEmpty() && signature != settings)

    /** A disabled draft is not a stopped live route until Apply succeeds. */
    fun cardPending(draft: AppRoute, applied: AppRoute?, known: Boolean): Boolean =
        known && if (applied != null) draft != applied else draft.enabled && draft.assigned
}

/** Ключ группы выхода: сайты по другому пути и запрещённые узлы. */
internal data class SiteKey(val first: List<String>, val second: Long, val blocked: List<String>, val smartDns: Boolean = false,
    val smartDnsPolicy: AppSmartDns? = null)
