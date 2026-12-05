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
        if (now.phase.occupies) {
            if (now.owner != owner || now.phase == VpnPhase.STOPPING)
                return VpnDecision(false, refusal = "Сначала выключите текущий VPN и дождитесь его остановки")
            if (origin == VpnOrigin.AUTOMATIC)
                return VpnDecision(false, refusal = "VPN уже работает")
            return VpnDecision(true, request = now.request)
        }
        slot = VpnSlot(owner, VpnPhase.STARTING, "", clock(), ++requests)
        return VpnDecision(true, request = slot.request)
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

    /** Only events carrying the currently issued ticket may change the slot. */
    @Synchronized
    fun report(owner: VpnOwner, phase: VpnPhase, reason: String = "", request: Long = slot.request): Boolean {
        val now = slot
        if (request <= 0 || now.request != request || now.owner != owner) return false
        if (now.phase == VpnPhase.ERROR && phase != VpnPhase.IDLE) return false
        // STOP is terminal: a slow startup cannot report ACTIVE after cancellation.
        if (now.phase == VpnPhase.STOPPING && phase !in listOf(VpnPhase.IDLE, VpnPhase.ERROR)) return false
        slot = when (phase) {
            VpnPhase.IDLE -> VpnSlot(null, VpnPhase.IDLE, reason, clock(), now.request)
            else -> now.copy(phase = phase, reason = reason)
        }
        return true
    }
}
