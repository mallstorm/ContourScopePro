package ms.contour.scope.vpn.session

import android.content.Context
import android.content.Intent
import android.net.VpnService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Единственная точка запуска, переключения и остановки VPN «Контур».
 * Сервисы остаются исполнителями: они сообщают о своём состоянии и перед стартом занимают слот через [acquire].
 * Команды выполняются по очереди (методы синхронизированы).
 */
object VpnSessionManager {
    /** Есть ли у сервиса маршрутов туннель; задаётся самим сервисом (пока его класс не загружен, туннеля нет). */
    @Volatile var appRoutesRunning: () -> Boolean = { false }
    /** Проверка устаревшего состояния Hosts; задаётся приложением при старте (VpnStateRecovery). */
    @JvmStatic @Volatile var staleRepair: (Context) -> Boolean = { false }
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
        if (decision.accepted && owner.family != VpnFamily.APP_ROUTES) stopAppRoutesService(context)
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
        "XRAY" -> VpnOwner.HOSTS_XRAY
        "SINGBOX" -> VpnOwner.HOSTS_SINGBOX
        else -> VpnOwner.HOSTS_BASIC
    }

    @JvmStatic @JvmOverloads @Synchronized
    fun startHosts(context: Context, mode: String, singBoxId: String? = null) {
        val intent = VpnContract.intent(context, VpnContract.HOSTS_SERVICE, VpnContract.HOSTS_START).putExtra(VpnContract.HOSTS_MODE, mode)
        if (singBoxId != null) {
            intent.putExtra(VpnContract.HOSTS_SINGBOX_ID, singBoxId)
            context.getSharedPreferences(VpnContract.HOSTS_PREFS, Context.MODE_PRIVATE).edit()
                .putString(VpnContract.HOSTS_SINGBOX_ID, singBoxId).apply()
        }
        acquire(context, hostsOwner(mode))
        context.startForegroundService(intent)
    }

    @JvmStatic @Synchronized fun stopHosts(context: Context) {
        machine.stopping(VpnFamily.HOSTS); publish()
        sendHostsStop(context)
    }

    /** Применить изменения адресов и DNS к работающему VPN. */
    @JvmStatic fun reloadHosts(context: Context) = hostsCommand(context, VpnContract.HOSTS_RELOAD, foreground = true)

    /** Запись трафика и инспектор работающего туннеля. */
    @JvmStatic @JvmOverloads
    fun hostsCommand(context: Context, action: String, filter: String? = null, foreground: Boolean = false) {
        val intent = VpnContract.intent(context, VpnContract.HOSTS_SERVICE, action)
        if (filter != null) intent.putExtra("filter", filter)
        if (foreground) context.startForegroundService(intent) else context.startService(intent)
    }

    private fun sendHostsStop(context: Context) {
        context.startService(VpnContract.intent(context, VpnContract.HOSTS_SERVICE, VpnContract.HOSTS_STOP))
    }

    /** Сообщение HostsVpnService. [guard] — поднят ли защитный туннель. */
    @JvmStatic fun reportHosts(lifecycle: String, mode: String, message: String, guard: Boolean) {
        val owner = if (mode.isEmpty()) slot.owner?.takeIf { it.family == VpnFamily.HOSTS } ?: VpnOwner.HOSTS_BASIC else hostsOwner(mode)
        report(owner, hostsPhase(lifecycle, guard), message)
    }

    fun hostsPhase(lifecycle: String, guard: Boolean): VpnPhase = when (lifecycle) {
        "STARTING" -> if (guard) VpnPhase.SWITCHING else VpnPhase.STARTING
        "ACTIVE" -> VpnPhase.ACTIVE
        "STOPPING" -> VpnPhase.STOPPING
        "ERROR" -> if (guard) VpnPhase.BLOCKED else VpnPhase.ERROR
        else -> if (guard) VpnPhase.SWITCHING else VpnPhase.IDLE
    }

    // ---------- маршруты по приложениям ----------
    /** Первый запуск и «Применить». Чужой VPN сервис сам не заменяет и сообщает об этом. */
    @JvmStatic @Synchronized fun startAppRoutes(context: Context) {
        acquire(context, VpnOwner.APP_ROUTES)
        context.startForegroundService(VpnContract.intent(context, VpnContract.APP_ROUTES_SERVICE, VpnContract.APP_ROUTES_START))
    }

    @JvmStatic @Synchronized fun stopAppRoutes(context: Context) {
        machine.stopping(VpnFamily.APP_ROUTES); publish()
        stopAppRoutesService(context)
    }

    /** Без работающего туннеля команда не посылается: незачем поднимать сервис ради остановки (особенно из фона). */
    private fun stopAppRoutesService(context: Context) {
        if (!appRoutesRunning()) return
        context.startService(VpnContract.intent(context, VpnContract.APP_ROUTES_SERVICE, VpnContract.APP_ROUTES_STOP))
    }

    // ---------- обход DPI ----------
    /** Запуск обхода DPI: VPN-режимы занимают слот, режим локального прокси — нет. */
    fun startDpi(context: Context, isVpn: Boolean, origin: VpnOrigin = VpnOrigin.USER): Boolean {
        if (isVpn && !acquire(context, VpnOwner.DPI_VPN, origin)) return false
        val service = if (isVpn) VpnContract.DPI_VPN_SERVICE else VpnContract.DPI_PROXY_SERVICE
        context.startForegroundService(VpnContract.intent(context, service, VpnContract.DPI_START))
        return true
    }

    fun stopDpi(context: Context) {
        context.startService(VpnContract.intent(context, VpnContract.DPI_PROXY_SERVICE, VpnContract.DPI_STOP))
        synchronized(this) { machine.stopping(VpnFamily.DPI); publish() }
        sendDpiVpnStop(context)
    }

    private fun sendDpiVpnStop(context: Context) {
        context.startService(VpnContract.intent(context, VpnContract.DPI_VPN_SERVICE, VpnContract.DPI_STOP))
    }

    // ---------- после перезапуска процесса ----------
    /** Сверяет сохранённое состояние Hosts с действительностью. true — устаревшее состояние исправлено. */
    @JvmStatic fun recover(context: Context): Boolean {
        val repaired = staleRepair(context)
        val prefs = context.getSharedPreferences(VpnContract.HOSTS_PREFS, Context.MODE_PRIVATE)
        val lifecycle = prefs.getString(VpnContract.HOSTS_STATE_KEY, "OFF") ?: "OFF"
        if (lifecycle == "ACTIVE" && !slot.phase.occupies)
            reportHosts(lifecycle, prefs.getString("mode", "").orEmpty(), prefs.getString("message", "").orEmpty(), false)
        return repaired
    }
}
