package ms.contour.scope.vpn.session

/** Кому принадлежит единственный VPN-слот Android внутри «Контур». */
enum class VpnOwner(val family: VpnFamily) {
    HOSTS_BASIC(VpnFamily.HOSTS), HOSTS_XRAY(VpnFamily.HOSTS), HOSTS_SINGBOX(VpnFamily.HOSTS),
    APP_ROUTES(VpnFamily.APP_ROUTES), DPI_VPN(VpnFamily.DPI)
}

/** Сервис-исполнитель: режимы одной семьи переключает сам сервис. */
enum class VpnFamily { HOSTS, APP_ROUTES, DPI }

enum class VpnPhase {
    IDLE, AWAITING_CONSENT, STARTING, ACTIVE, SWITCHING, BLOCKED, STOPPING, ERROR;

    /** Слот занят: туннель есть, поднимается, держит защиту или ещё закрывается. */
    val occupies: Boolean get() = this == STARTING || this == ACTIVE || this == SWITCHING || this == BLOCKED || this == STOPPING
}

/** USER — действие пользователя; AUTOMATIC — загрузка телефона и фоновые задачи: чужой сеанс они не вытесняют. */
enum class VpnOrigin { USER, AUTOMATIC }

data class VpnSlot(
    val owner: VpnOwner? = null,
    val phase: VpnPhase = VpnPhase.IDLE,
    val reason: String = "",
    val since: Long = 0,
    /** Номер последнего принятого запроса. */
    val request: Long = 0
) {
    fun busy(family: VpnFamily) = owner?.family == family && phase.occupies
}

data class VpnDecision(val accepted: Boolean, val release: VpnFamily? = null, val request: Long = 0, val refusal: String = "")

/** Правила владения слотом. Без Android: проверяется обычными тестами. */
class VpnSlotMachine(private val clock: () -> Long = System::currentTimeMillis) {
    var slot = VpnSlot()
        private set
    private var requests = 0L

    @Synchronized
    fun request(owner: VpnOwner, origin: VpnOrigin = VpnOrigin.USER): VpnDecision {
        val now = slot
        val foreign = now.phase.occupies && now.owner?.family != owner.family
        if (foreign && origin == VpnOrigin.AUTOMATIC) return VpnDecision(false, refusal = "VPN-слот занят другим режимом")
        // Маршруты по приложениям не заменяют чужой VPN молча: пользователь сначала выключает его сам.
        // Исключение — тот, что уже выключается.
        if (foreign && owner == VpnOwner.APP_ROUTES && now.phase != VpnPhase.STOPPING)
            return VpnDecision(false, refusal = "Сначала выключите другой VPN «Контур»")
        val release = if (foreign) now.owner?.family else null
        val phase = if (now.phase.occupies && now.phase != VpnPhase.STOPPING) VpnPhase.SWITCHING else VpnPhase.STARTING
        // Повторный запрос того же уже работающего режима (применение изменений) не меняет время старта.
        val since = if (now.owner == owner && now.phase.occupies) now.since else clock()
        slot = VpnSlot(owner, phase, "", since, ++requests)
        return VpnDecision(true, release, requests)
    }

    @Synchronized
    fun awaitConsent(owner: VpnOwner) {
        if (!slot.phase.occupies) slot = VpnSlot(owner, VpnPhase.AWAITING_CONSENT, "", clock(), slot.request)
    }

    @Synchronized
    fun consentDenied(owner: VpnOwner) {
        if (slot.owner == owner && slot.phase == VpnPhase.AWAITING_CONSENT)
            slot = VpnSlot(null, VpnPhase.IDLE, "Разрешение VPN не предоставлено", clock(), slot.request)
    }

    /** Пользователь попросил выключить режим. */
    @Synchronized
    fun stopping(family: VpnFamily) {
        if (slot.owner?.family == family && slot.phase.occupies) slot = slot.copy(phase = VpnPhase.STOPPING, reason = "")
    }

    /**
     * Сообщение сервиса о себе. Ответ вытесненного или отменённого запуска не меняет состояние нового владельца.
     * Если слот свободен, а сервис сообщает о работающем туннеле (перезапуск Android), он становится владельцем.
     */
    @Synchronized
    fun report(owner: VpnOwner, phase: VpnPhase, reason: String = ""): Boolean {
        val now = slot
        val own = now.owner?.family == owner.family
        if (!own) {
            if (now.phase.occupies || !(phase.occupies && phase != VpnPhase.STOPPING)) return false
        }
        slot = when (phase) {
            VpnPhase.IDLE -> VpnSlot(null, VpnPhase.IDLE, reason, clock(), now.request)
            else -> VpnSlot(owner, phase, reason, if (own && now.owner == owner && now.since > 0) now.since else clock(), now.request)
        }
        return true
    }
}
