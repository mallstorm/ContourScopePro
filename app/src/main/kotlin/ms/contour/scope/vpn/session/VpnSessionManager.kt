package ms.contour.scope.vpn.session

import android.content.Context
import android.content.Intent
import android.net.VpnService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Owns session tickets. Switching requires explicit stop and acknowledged release. */
object VpnSessionManager {
    @Volatile var appRoutesRunning: () -> Boolean = { false }
    @JvmStatic @Volatile var staleRepair: (Context) -> Boolean = { false }
    private val machine = VpnSlotMachine()
    private val _state = MutableStateFlow(VpnSlot())
    val state: StateFlow<VpnSlot> = _state.asStateFlow()
    val slot: VpnSlot get() = machine.slot
    private var client = ""
    private var dispatchedTicket = 0L
    private var temporaryCoreTicket = 0L
    private var temporaryCoreSequence = 0L

    /** A short-lived non-VPN core operation. No VPN slot/profile is changed.
     * Reserve only after the user has released the ordinary VPN. */
    @Synchronized fun reserveTemporaryCore(): Long {
        if (temporaryCoreTicket != 0L || slot.phase !in setOf(VpnPhase.IDLE,VpnPhase.ERROR)) return 0L
        temporaryCoreTicket = ++temporaryCoreSequence
        return temporaryCoreTicket
    }
    @Synchronized fun releaseTemporaryCore(ticket: Long) {
        if (ticket != 0L && temporaryCoreTicket == ticket) temporaryCoreTicket = 0L
    }
    @Synchronized fun temporaryCoreBusy() = temporaryCoreTicket != 0L
    @Synchronized fun ownsTemporaryCore(ticket: Long) =
        ticket != 0L && temporaryCoreTicket == ticket && !slot.phase.occupies

    private fun publish() { _state.value = machine.slot }

    @JvmStatic fun consentIntent(context: Context): Intent? = VpnService.prepare(context)
    @JvmStatic @Synchronized fun consentIntent(context: Context, owner: VpnOwner): Intent? {
        val intent = VpnService.prepare(context)
        if (intent != null) { machine.awaitConsent(owner); publish() }
        return intent
    }
    @JvmStatic @Synchronized fun consentDenied(owner: VpnOwner) { machine.consentDenied(owner); publish() }

    /** Compatibility for tests/callers: services must validate an issued ticket, not acquire again. */
    @JvmStatic @JvmOverloads @Synchronized
    fun acquire(context: Context, owner: VpnOwner, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        if (temporaryCoreBusy()) return false
        val d = machine.request(owner, origin); publish(); return d.accepted
    }

    @JvmStatic fun ticket(intent: Intent?): Long = intent?.getLongExtra(VpnContract.SESSION, 0L) ?: 0L
    @JvmStatic @Synchronized fun owns(owner: VpnOwner, ticket: Long): Boolean =
        ticket > 0 && slot.owner == owner && slot.request == ticket && slot.phase.occupies
    @JvmStatic @Synchronized fun acceptsStart(owner: VpnOwner, ticket: Long): Boolean =
        owns(owner, ticket) && slot.phase != VpnPhase.STOPPING
    @JvmStatic @Synchronized fun ownsHosts(ticket: Long): Boolean = ticket > 0 && slot.request == ticket && slot.owner?.family == VpnFamily.HOSTS && slot.phase.occupies
    @JvmStatic @Synchronized fun acceptsHostsStart(ticket: Long): Boolean = ownsHosts(ticket) && slot.phase != VpnPhase.STOPPING
    @Synchronized internal fun userOwnsActiveXray(ticket: Long): Boolean =
        ticket > 0 && slot.request == ticket && slot.owner == VpnOwner.HOSTS_XRAY && slot.phase == VpnPhase.ACTIVE && client == "user"

    @JvmStatic @Synchronized fun uceOwnsHostSession(): Boolean =
        client == "uce" && slot.owner?.family == VpnFamily.HOSTS && slot.phase == VpnPhase.ACTIVE

    @JvmStatic @JvmOverloads @Synchronized
    fun report(owner: VpnOwner, phase: VpnPhase, reason: String = "", ticket: Long = 0L): Boolean {
        val accepted = machine.report(owner, phase, reason, ticket)
        if (accepted) { if (phase == VpnPhase.IDLE || phase == VpnPhase.ERROR) client = ""; publish() }
        return accepted
    }

    fun hostsOwner(mode: String?): VpnOwner = when (mode) {
        "XRAY" -> VpnOwner.HOSTS_XRAY
        "SINGBOX" -> VpnOwner.HOSTS_SINGBOX
        else -> VpnOwner.HOSTS_BASIC
    }

    /** Reserve before UCE modifies shared profile metadata. Failure leaves the old owner untouched. */
    @Synchronized fun reserveHosts(mode: String, requester: String): Long {
        check(!temporaryCoreBusy()) { "Идёт разовая регистрация WARP. Дождитесь завершения." }
        check(!slot.phase.occupies || client == requester) { "VPN занят другим разделом. Сначала выключите его" }
        val d = machine.request(hostsOwner(mode))
        check(d.accepted) { d.refusal }
        client = requester; publish(); return d.request
    }

    @Synchronized private fun start(context: Context, owner: VpnOwner, intent: Intent, origin: VpnOrigin, requester: String): Long {
        check(!temporaryCoreBusy()) { "Идёт разовая регистрация WARP. Дождитесь завершения." }
        check(!slot.phase.occupies || client == requester) { "VPN занят другим разделом. Сначала выключите его" }
        val d = machine.request(owner, origin)
        check(d.accepted) { d.refusal }
        client = requester; publish()
        try { context.startForegroundService(intent.putExtra(VpnContract.SESSION, d.request)); dispatchedTicket = d.request }
        catch (e: Exception) {
            // Do not leave a failed initial dispatch looking like STARTING. Reapplying an existing service did not stop it.
            if (dispatchedTicket != d.request) report(owner, VpnPhase.ERROR, e.message ?: "Android отклонил запуск", d.request)
            throw e
        }
        return d.request
    }

    @JvmStatic @JvmOverloads @Synchronized
    fun startHosts(context: Context, mode: String, singBoxId: String? = null, requester: String = "user", direct: Boolean? = null): Long {
        val intent = VpnContract.intent(context, VpnContract.HOSTS_SERVICE, VpnContract.HOSTS_START).putExtra(VpnContract.HOSTS_MODE, mode)
        if (singBoxId != null) intent.putExtra(VpnContract.HOSTS_SINGBOX_ID, singBoxId)
        if (direct != null) intent.putExtra(VpnContract.HOSTS_DIRECT, direct)
        return start(context, hostsOwner(mode), intent, VpnOrigin.USER, requester)
    }

    @JvmStatic @JvmOverloads @Synchronized fun stopHosts(context: Context, ticket: Long = slot.request): Boolean =
        stop(context, VpnFamily.HOSTS, VpnContract.HOSTS_SERVICE, VpnContract.HOSTS_STOP, ticket)
    @JvmStatic @Synchronized fun stopAppRoutes(context: Context): Boolean {
        VpnRestoreStore.setRoutesWanted(context, false)
        return stop(context, VpnFamily.APP_ROUTES, VpnContract.APP_ROUTES_SERVICE, VpnContract.APP_ROUTES_STOP, slot.request)
    }
    @Synchronized private fun stop(context: Context, family: VpnFamily, service: String, action: String, ticket: Long): Boolean {
        val owner = slot.owner ?: return false
        if (owner.family != family || !owns(owner, ticket)) return false
        if (dispatchedTicket != ticket) { report(owner, VpnPhase.IDLE, "Запуск отменён", ticket); return true }
        val intent = VpnContract.intent(context, service, action).putExtra(VpnContract.SESSION, ticket)
        // Only mark STOPPING after Android accepted dispatch.
        context.startService(intent)
        machine.stopping(family); publish(); return true
    }

    /** Serialize a disconnected catalogue selection with competing VPN starts. No runtime mutation. */
    @Synchronized internal fun selectWhileIdle(expectedTicket: Long, commit: () -> Unit): Boolean {
        if (slot.request != expectedTicket || slot.phase !in setOf(VpnPhase.IDLE, VpnPhase.ERROR)) return false
        commit()
        return true
    }

    /** Scoped to the user-owned running Xray session, never a different VPN mode or UCE. */
    @Synchronized fun rotateHostsXray(context: Context, ticket: Long, request: Long, from: String, to: String): Boolean {
        if (ticket <= 0 || slot.request != ticket || dispatchedTicket != ticket ||
            slot.owner != VpnOwner.HOSTS_XRAY || slot.phase != VpnPhase.ACTIVE || client != "user") return false
        val intent = VpnContract.intent(context, VpnContract.HOSTS_SERVICE, VpnContract.HOSTS_ROTATE)
            .putExtra(VpnContract.SESSION, ticket).putExtra(VpnContract.ROTATION_ID, request)
            .putExtra(VpnContract.ROTATION_FROM, from).putExtra(VpnContract.ROTATION_TO, to)
        return context.startService(intent) != null
    }

    @JvmStatic fun reloadHosts(context: Context) = hostsCommand(context, VpnContract.HOSTS_RELOAD, foreground = true)
    @JvmStatic @JvmOverloads @Synchronized
    fun hostsCommand(context: Context, action: String, filter: String? = null, foreground: Boolean = false) {
        if (slot.owner?.family != VpnFamily.HOSTS || !slot.phase.occupies) return
        val intent = VpnContract.intent(context, VpnContract.HOSTS_SERVICE, action).putExtra(VpnContract.SESSION, slot.request)
        if (filter != null) intent.putExtra("filter", filter)
        if (foreground) context.startForegroundService(intent) else context.startService(intent)
    }

    @JvmStatic fun reportHosts(lifecycle: String, mode: String, message: String, guard: Boolean, ticket: Long): Boolean {
        val owner = slot.owner?.takeIf { it.family == VpnFamily.HOSTS && slot.request == ticket } ?: return false
        return report(owner, hostsPhase(lifecycle, guard), message, ticket)
    }
    fun hostsPhase(lifecycle: String, guard: Boolean): VpnPhase = when (lifecycle) {
        "STARTING" -> if (guard) VpnPhase.SWITCHING else VpnPhase.STARTING
        "ACTIVE" -> VpnPhase.ACTIVE
        "STOPPING" -> VpnPhase.STOPPING
        "ERROR" -> if (guard) VpnPhase.BLOCKED else VpnPhase.ERROR
        else -> if (guard) VpnPhase.SWITCHING else VpnPhase.IDLE
    }
    @JvmStatic @JvmOverloads @Synchronized
    fun startAppRoutes(context: Context, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        if (origin == VpnOrigin.AUTOMATIC) {
            check(!slot.phase.occupies) { "VPN уже работает" }
            if (!VpnRestoreStore.routesWanted(context)) return false
        }
        val intent = VpnContract.intent(context, VpnContract.APP_ROUTES_SERVICE, VpnContract.APP_ROUTES_START)
            .putExtra(VpnContract.AUTOMATIC_RESTORE, origin == VpnOrigin.AUTOMATIC)
        start(context, VpnOwner.APP_ROUTES, intent, origin, "appRoutes")
        if (origin == VpnOrigin.USER) VpnRestoreStore.setRoutesWanted(context, true)
        return true
    }
    @Synchronized fun startDpi(context: Context, isVpn: Boolean, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        if (!isVpn) {
            context.startForegroundService(VpnContract.intent(context, VpnContract.DPI_PROXY_SERVICE, VpnContract.DPI_START))
            if (origin == VpnOrigin.USER) VpnRestoreStore.setDpiWanted(context, true)
            return true
        }
        return try {
            start(context, VpnOwner.DPI_VPN, VpnContract.intent(context, VpnContract.DPI_VPN_SERVICE, VpnContract.DPI_START), origin, "dpi")
            if (origin == VpnOrigin.USER) VpnRestoreStore.setDpiWanted(context, true)
            true
        } catch (_: IllegalStateException) { false }
    }
    /** App route stop notification is also issued through the VPN contract. */
    fun appRoutesStopPendingIntent(context: Context, ticket: Long): android.app.PendingIntent {
        val intent = VpnContract.intent(context, VpnContract.APP_ROUTES_SERVICE, VpnContract.APP_ROUTES_STOP)
            .putExtra(VpnContract.SESSION, ticket)
        return android.app.PendingIntent.getService(context, 1, intent,
            android.app.PendingIntent.FLAG_IMMUTABLE or android.app.PendingIntent.FLAG_UPDATE_CURRENT)
    }
    /** Notification actions address the owning service and carry its session ticket. */
    fun dpiStopPendingIntent(context: Context, ticket: Long): android.app.PendingIntent {
        val target = if (ticket > 0L) VpnContract.DPI_VPN_SERVICE else VpnContract.DPI_PROXY_SERVICE
        val intent = VpnContract.intent(context, target, VpnContract.DPI_STOP)
        if (ticket > 0L) intent.putExtra(VpnContract.SESSION, ticket)
        return android.app.PendingIntent.getService(context, if (ticket > 0L) 2 else 1, intent,
            android.app.PendingIntent.FLAG_IMMUTABLE or android.app.PendingIntent.FLAG_UPDATE_CURRENT)
    }
    @Synchronized fun stopDpi(context: Context) {
        VpnRestoreStore.setDpiWanted(context, false)
        context.startService(VpnContract.intent(context, VpnContract.DPI_PROXY_SERVICE, VpnContract.DPI_STOP))
        stop(context, VpnFamily.DPI, VpnContract.DPI_VPN_SERVICE, VpnContract.DPI_STOP, slot.request)
    }
    /** Preferences do not prove an active TUN and cannot recreate ownership. */
    @JvmStatic fun recover(context: Context): Boolean = staleRepair(context)
}
