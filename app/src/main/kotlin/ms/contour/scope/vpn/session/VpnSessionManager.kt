package ms.contour.scope.vpn.session

import android.content.Context
import android.content.Intent
import android.net.VpnService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import ms.contour.scope.HostsVpnService
import ms.contour.scope.VpnStateRecovery
import ms.contour.scope.dpi.DpiConfig
import ms.contour.scope.dpi.DpiService
import ms.contour.scope.dpi.DpiVpnService
import ms.contour.scope.uce.AppRouteService

/**
 * Единственная точка запуска, переключения и остановки VPN «Контур».
 * Сервисы остаются исполнителями: они сообщают о своём состоянии и перед стартом занимают слот через [acquire].
 * Команды выполняются по очереди (методы синхронизированы).
 */
object VpnSessionManager {
    private val machine = VpnSlotMachine()
    private val _state = MutableStateFlow(VpnSlot())
    val state: StateFlow<VpnSlot> = _state.asStateFlow()
    val slot: VpnSlot get() = machine.slot

    private fun publish() { _state.value = machine.slot }

    // ---------- разрешение Android ----------
    /** null — разрешение уже есть. */
    @JvmStatic fun consentIntent(context: Context): Intent? = VpnService.prepare(context)

    /** То же, но отмечает ожидание ответа пользователя для [owner]. */
    @JvmStatic @Synchronized fun consentIntent(context: Context, owner: VpnOwner): Intent? {
        val intent = VpnService.prepare(context)
        if (intent != null) { machine.awaitConsent(owner); publish() }
        return intent
    }

    @JvmStatic @Synchronized fun consentDenied(owner: VpnOwner) { machine.consentDenied(owner); publish() }

    // ---------- слот ----------
    /** Занять слот. Вытесняемый режим останавливается здесь и только здесь. false — отказ, состояние не изменилось. */
    @JvmStatic @JvmOverloads @Synchronized
    fun acquire(context: Context, owner: VpnOwner, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        val decision = machine.request(owner, origin)
        // Маршруты по приложениям могли быть запущены до того, как менеджер о них узнал: стоп без работы безвреден.
        if (decision.accepted && owner.family != VpnFamily.APP_ROUTES) AppRouteService.stop(context)
        when (decision.release) {
            VpnFamily.HOSTS -> sendHostsStop(context)
            VpnFamily.DPI -> sendDpiVpnStop(context)
            else -> Unit
        }
        publish()
        return decision.accepted
    }

    @JvmStatic @JvmOverloads @Synchronized
    fun report(owner: VpnOwner, phase: VpnPhase, reason: String = "") { machine.report(owner, phase, reason); publish() }

    // ---------- Hosts / Xray / sing-box ----------
    fun hostsOwner(mode: String?): VpnOwner = when (mode) {
        HostsVpnService.MODE_XRAY -> VpnOwner.HOSTS_XRAY
        HostsVpnService.MODE_SINGBOX -> VpnOwner.HOSTS_SINGBOX
        else -> VpnOwner.HOSTS_BASIC
    }

    @JvmStatic @JvmOverloads @Synchronized
    fun startHosts(context: Context, mode: String, singBoxId: String? = null) {
        val intent = Intent(context, HostsVpnService::class.java).setAction(HostsVpnService.ACTION_START)
            .putExtra(HostsVpnService.EXTRA_MODE, mode)
        if (singBoxId != null) {
            intent.putExtra(HostsVpnService.EXTRA_SINGBOX_ID, singBoxId)
            context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE).edit()
                .putString(HostsVpnService.EXTRA_SINGBOX_ID, singBoxId).apply()
        }
        acquire(context, hostsOwner(mode))
        context.startForegroundService(intent)
    }

    @JvmStatic @Synchronized fun stopHosts(context: Context) {
        machine.stopping(VpnFamily.HOSTS); publish()
        sendHostsStop(context)
    }

    /** Применить изменения адресов и DNS к работающему VPN. */
    @JvmStatic fun reloadHosts(context: Context) = hostsCommand(context, HostsVpnService.ACTION_RELOAD, foreground = true)

    /** Запись трафика и инспектор работающего туннеля. */
    @JvmStatic @JvmOverloads
    fun hostsCommand(context: Context, action: String, filter: String? = null, foreground: Boolean = false) {
        val intent = Intent(context, HostsVpnService::class.java).setAction(action)
        if (filter != null) intent.putExtra(HostsVpnService.EXTRA_FILTER, filter)
        if (foreground) context.startForegroundService(intent) else context.startService(intent)
    }

    private fun sendHostsStop(context: Context) {
        context.startService(Intent(context, HostsVpnService::class.java).setAction(HostsVpnService.ACTION_STOP))
    }

    /** Сообщение HostsVpnService. [guard] — поднят ли защитный туннель. */
    @JvmStatic fun reportHosts(lifecycle: String, mode: String, message: String, guard: Boolean) {
        val owner = if (mode.isEmpty()) slot.owner?.takeIf { it.family == VpnFamily.HOSTS } ?: VpnOwner.HOSTS_BASIC else hostsOwner(mode)
        report(owner, hostsPhase(lifecycle, guard), message)
    }

    fun hostsPhase(lifecycle: String, guard: Boolean): VpnPhase = when (lifecycle) {
        HostsVpnService.STATE_STARTING -> if (guard) VpnPhase.SWITCHING else VpnPhase.STARTING
        HostsVpnService.STATE_ACTIVE -> VpnPhase.ACTIVE
        HostsVpnService.STATE_STOPPING -> VpnPhase.STOPPING
        HostsVpnService.STATE_ERROR -> if (guard) VpnPhase.BLOCKED else VpnPhase.ERROR
        else -> if (guard) VpnPhase.SWITCHING else VpnPhase.IDLE
    }

    // ---------- маршруты по приложениям ----------
    /** Первый запуск и «Применить». Чужой VPN сервис сам не заменяет и сообщает об этом. */
    @JvmStatic @Synchronized fun startAppRoutes(context: Context) {
        acquire(context, VpnOwner.APP_ROUTES)
        AppRouteService.start(context)
    }

    @JvmStatic @Synchronized fun stopAppRoutes(context: Context) {
        machine.stopping(VpnFamily.APP_ROUTES); publish()
        AppRouteService.stop(context)
    }

    // ---------- обход DPI ----------
    /** Запуск обхода DPI: VPN-режимы занимают слот, режим локального прокси — нет. */
    fun startDpi(context: Context, config: DpiConfig, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        if (config.isVpn && !acquire(context, VpnOwner.DPI_VPN, origin)) return false
        val service = if (config.isVpn) DpiVpnService::class.java else DpiService::class.java
        context.startForegroundService(Intent(context, service).setAction(DpiService.ACTION_START))
        return true
    }

    fun stopDpi(context: Context) {
        context.startService(Intent(context, DpiService::class.java).setAction(DpiService.ACTION_STOP))
        synchronized(this) { machine.stopping(VpnFamily.DPI); publish() }
        sendDpiVpnStop(context)
    }

    private fun sendDpiVpnStop(context: Context) {
        context.startService(Intent(context, DpiVpnService::class.java).setAction(DpiService.ACTION_STOP))
    }

    // ---------- после перезапуска процесса ----------
    /** Сверяет сохранённое состояние Hosts с действительностью. true — устаревшее состояние исправлено. */
    @JvmStatic fun recover(context: Context): Boolean {
        val repaired = VpnStateRecovery.recoverIfStale(context)
        val prefs = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
        val lifecycle = prefs.getString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_OFF) ?: HostsVpnService.STATE_OFF
        if (lifecycle == HostsVpnService.STATE_ACTIVE && !slot.phase.occupies)
            reportHosts(lifecycle, prefs.getString("mode", "").orEmpty(), prefs.getString("message", "").orEmpty(), false)
        return repaired
    }
}
