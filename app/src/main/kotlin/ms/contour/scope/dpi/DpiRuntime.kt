package ms.contour.scope.dpi

import android.content.Context
import android.content.Intent
import android.net.VpnService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

enum class DpiPhase { STOPPED, STARTING, RUNNING, ERROR }

data class DpiTunnelCounters(val txPackets: Long, val txBytes: Long, val rxPackets: Long, val rxBytes: Long) {
    companion object {
        /** HEV JNI returns txPackets, txBytes, rxPackets, rxBytes. Unknown is null. */
        fun fromHev(values: LongArray?): DpiTunnelCounters? =
            values?.takeIf { it.size == 4 && it.all { x -> x >= 0 } }?.let { DpiTunnelCounters(it[0], it[1], it[2], it[3]) }
    }
}

data class DpiState(
    val phase: DpiPhase = DpiPhase.STOPPED,
    val mode: String = "",
    val message: String = "",
    val port: Int = 0,
    val since: Long = 0,
    val restarts: Int = 0,
    val log: List<String> = emptyList(),
    /** Сколько раз наблюдатель сам менял стратегию с момента запуска. */
    val switches: Int = 0,
    /** Активная строка стратегии (после возможного отката или автопереключения). */
    val line: String = "",
    /** Итог последней проверки наблюдателя: сколько контрольных сайтов открылось. */
    val lastCheck: String = "",
    val tunnelCounters: DpiTunnelCounters? = null,
    val gatewayTraffic: GatewayTraffic? = null,
)

/** Only live transitional/failure state is shown below the strategy controls.
 * RUNNING and STOPPED never reuse a previous restart message. */
internal fun dpiStrategyRuntimeMessage(state: DpiState): String? =
    when (state.phase) {
        DpiPhase.STARTING, DpiPhase.ERROR -> state.message.takeIf { it.isNotBlank() }
        DpiPhase.RUNNING, DpiPhase.STOPPED -> null
    }

/**
 * Общий для сервисов движок: запускает ciadpi по настройкам, следит за процессом и перезапускает его при падении.
 * Один экземпляр на приложение — «основной» SOCKS5-порт, который используют режим прокси, VPN, браузер и цепочка Xray.
 *
 * Устойчивость:
 *  • строка, которую движок не принял, явно помечается ошибкой; не выдаём другую стратегию за выбранную;
 *  • процесс, упавший не более 5 раз в минуту, перезапускается;
 *  • наблюдатель раз в ~75 секунд открывает через обход заблокированные сайты последнего подбора и, если они перестали
 *    открываться (при этом интернет жив), переключается на следующую лучшую стратегию из сохранённых результатов.
 */
object DpiRuntime {
    private val _state = MutableStateFlow(DpiState())
    val state: StateFlow<DpiState> = _state.asStateFlow()

    @Volatile private var engine: DpiEngine? = null
    @Volatile private var supervisor: Thread? = null
    @Volatile private var watcher: Thread? = null
    @Volatile private var trafficMonitor: Thread? = null
    @Volatile private var stopping = false
    @Volatile private var generation = 0L
    private fun current(token: Long) = !stopping && generation == token
    @Volatile private var planned = false
    @Volatile private var owner: String = ""
    @Volatile private var activeConfig: DpiConfig? = null
    private var processEpoch = 0L
    private const val WATCH_INTERVAL_MS = 75_000L

    val running: Boolean get() = _state.value.phase == DpiPhase.RUNNING
    val port: Int get() = if (running) _state.value.port else 0
    fun ownedBy(who: String) = owner == who

    @Synchronized fun evidenceStamp(context: Context): DpiEvidence.Stamp? {
        val cfg = activeConfig ?: return null
        if (!running || engine?.isAlive != true) return null
        val network = DpiSearch.networkKey(context)
        if (network.isBlank()) return null
        return DpiEvidence.Stamp(processEpoch, port, cfg.effectiveLine(), network, DpiEvidence.configKey(cfg))
    }

    fun reloadCandidate(draft: DpiConfig): DpiConfig =
        activeConfig?.let { DpiEvidence.reloadedSettings(it, draft) } ?: draft

    fun interfaceChangePending(draft: DpiConfig): Boolean =
        activeConfig?.let { DpiEvidence.interfaceChangePending(it, draft) } == true

    fun start(context: Context, config: DpiConfig, who: String): Boolean {
        val token = synchronized(this) {
            if (running) return owner == who
            if (_state.value.phase == DpiPhase.STARTING && owner.isNotEmpty()) return false
            stopLocked()
            stopping = false
            owner = who
            _state.value = DpiState(DpiPhase.STARTING, config.mode, "Проверяю контрольные сайты…", line = config.effectiveLine())
            generation
        }
        // No locks while doing network checks: Stop/cancellation must remain responsive.
        val control = DpiControlGate.verify(context.applicationContext, config)
        return synchronized(this) {
            if (!current(token) || owner != who) return@synchronized false
            if (!control.ok || !DpiControlGate.verified(context, config)) {
                owner = ""
                _state.value = DpiState(DpiPhase.ERROR, config.mode,
                    if (!control.ok) control.message else "Сеть изменилась — повторите контроль", line = config.effectiveLine())
                return@synchronized false
            }
            startChecked(context, config, who, control.message)
        }
    }

    private fun startChecked(context: Context, config: DpiConfig, who: String, controlMessage: String): Boolean {
        stopLocked()
        stopping = false
        planned = false
        owner = who
        val app = context.applicationContext
        val preferred = if (who == "service" && config.mode == "proxy") DpiStore.preferredProxyPort(app, config.port) else config.port
        val wanted = try { if (config.isVpn || !DpiEngine.portFree(preferred)) DpiEngine.freePort() else preferred } catch (x: Exception) {
            _state.value = DpiState(DpiPhase.ERROR, config.mode, "Не удалось выделить локальный порт: " + (x.message ?: x.javaClass.simpleName))
            owner = ""; return false
        }
        _state.value = DpiState(DpiPhase.STARTING, config.mode, "Запуск byedpi…", wanted, line = config.effectiveLine())
        val cfg = config
        val e = DpiEngine(app)
        val err = e.start(cfg.args(wanted), telemetry = true)
        if (err != null) {
            e.stop()
            _state.value = DpiState(DpiPhase.ERROR, config.mode,
                "Выбранная стратегия не запущена: $err", wanted, log = e.logLines, line = cfg.effectiveLine())
            owner = ""
            return false
        }
        engine = e
        processEpoch++
        activeConfig = cfg
        if (who == "service" && config.mode == "proxy") DpiStore.rememberProxyPort(app, config.port, wanted)
        val portNote = if (cfg.isVpn) "Локальный прокси готов" else if (wanted != cfg.port) "Порт ${cfg.port} занят, использован $wanted" else "Локальный прокси готов"
        _state.value = DpiState(DpiPhase.RUNNING, cfg.mode, portNote, wanted, System.currentTimeMillis(), log = e.logLines, line = cfg.effectiveLine(), lastCheck = controlMessage)
        supervise(app, wanted, generation)
        watch(app, wanted, generation)
        val token = generation
        trafficMonitor = Thread({
            val meter = GatewayMeter()
            while (current(token)) {
                synchronized(this) {
                    if (current(token) && running) {
                        val measured = meter.update(processEpoch, engine?.traffic, android.os.SystemClock.elapsedRealtime())
                        _state.update { it.copy(gatewayTraffic = measured) }
                    }
                }
                try { Thread.sleep(1000) } catch (_: InterruptedException) { break }
            }
        }, "dpi-traffic").apply { isDaemon = true; start() }
        return true
    }

    private fun supervise(app: Context, wanted: Int, token: Long) {
        val t = Thread({
            var restarts = 0
            val times = ArrayDeque<Long>()
            while (current(token)) {
                val e = engine ?: break
                e.waitExit()
                if (!current(token)) break
                val config = synchronized(this) {
                    if (!current(token)) null
                    else {
                        if (planned) planned = false
                        else {
                            val now = android.os.SystemClock.elapsedRealtime()
                            times.addLast(now); while (times.isNotEmpty() && now - times.first() > 60_000) times.removeFirst()
                            restarts++
                        }
                        if (times.size > 5) {
                            _state.update { it.copy(phase = DpiPhase.ERROR, message = "byedpi постоянно падает: " + e.logLines.takeLast(3).joinToString(" | "), log = e.logLines) }
                            null
                        } else {
                            _state.update { it.copy(phase = DpiPhase.STARTING, gatewayTraffic = null, message = "Перезапуск byedpi…", restarts = restarts, log = e.logLines) }
                            activeConfig
                        }
                    }
                } ?: break
                try { Thread.sleep(500) } catch (_: InterruptedException) { break }
                if (!current(token)) break
                val control = DpiControlGate.verify(app, config)
                if (!current(token)) break
                val fresh = DpiEngine(app)
                val err = if (!control.ok || !DpiControlGate.verified(app, config)) {
                    if (control.ok) "Сеть изменилась — повторите контроль" else control.message
                } else try { fresh.start(config.args(wanted), telemetry = true) } catch (x: Exception) { x.message ?: "Сбой запуска" }
                val accepted = synchronized(this) {
                    if (!current(token)) false
                    else if (err != null) {
                        _state.update { it.copy(phase = DpiPhase.ERROR, message = err, log = fresh.logLines) }
                        false
                    } else {
                        engine = fresh
                        processEpoch++
                        _state.update { it.copy(phase = DpiPhase.RUNNING, message = "Локальный прокси готов (перезапусков: $restarts)",
                            since = System.currentTimeMillis(), restarts = restarts, log = fresh.logLines, line = config.effectiveLine(), lastCheck = control.message, gatewayTraffic = null) }
                        true
                    }
                }
                if (!accepted) { fresh.stop(); break }
            }
        }, "dpi-supervisor")
        t.isDaemon = true
        supervisor = t
        t.start()
    }

    /** Наблюдатель: проверяет работу обхода и при необходимости подменяет стратегию. */
    private fun watch(app: Context, wanted: Int, token: Long) {
        val t = Thread({
            var bad = 0
            val tried = mutableSetOf<String>()
            var lastNetwork = DpiSearch.networkKey(app)
            var lastEpoch = -1L
            while (current(token)) {
                try { Thread.sleep(WATCH_INTERVAL_MS) } catch (_: InterruptedException) { break }
                if (!current(token) || !running) continue
                val stamp = evidenceStamp(app)
                val network = stamp?.network.orEmpty()
                if (network != lastNetwork) {
                    bad = 0; tried.clear(); lastNetwork = network; DpiDns.clear()
                    synchronized(this) { if (current(token) && running) _state.update { it.copy(lastCheck = "Сеть изменилась: прежняя проверка не актуальна") } }
                }
                if (stamp == null) { bad = 0; continue }
                if (stamp.epoch != lastEpoch) { bad = 0; lastEpoch = stamp.epoch }
                val cfg = activeConfig ?: continue
                val saved = DpiStore.load(app)
                if (!saved.watchdog) continue
                val sites = DpiSites.parse(saved.searchSites)
                val probe = (DpiEvidence.quickSites(sites, 6) + sites.filter(DpiEvidence::isMediaEdge)).distinct()
                val results = probe.map { DpiProbe.https(it, wanted, 6000) }
                val controlHosts = DpiControlGate.verifiedControls(app, cfg).ifEmpty { DpiSites.control }
                val controlResults = controlHosts.map { DpiProbe.https(it, wanted, DpiControlGate.TIMEOUT_MS, DpiControlGate.READ_LIMIT) }
                val opened = results.count(DpiEvidence::meetsCriterion)
                val evidence = DpiEvidence.assess(probe, controlHosts, emptySet(), listOf(results + controlResults), false)
                val coreOk = if (DpiEvidence.isYoutube(sites)) evidence.websiteOk && evidence.mediaOk else opened * 2 >= probe.size
                val accepted = synchronized(this) {
                    if (!current(token) || !stamp.matches(evidenceStamp(app))) false
                    else {
                       _state.update { it.copy(lastCheck = "$opened из ${probe.size} подтверждено" +
                    (if (DpiEvidence.isYoutube(sites)) " · сайт: ${if (evidence.websiteOk) "OK" else "нет"} · CDN HTTPS: ${if (evidence.mediaOk) "OK" else "нет"} (не видео)" else "") +
                    if (evidence.controlsOk) " · контроль OK" else " · контроль не пройден: " + controlResults.filterNot { it.ok }.joinToString(", ") { it.host }) }
                       true
                    }
                }
                if (!accepted) { bad = 0; tried.clear(); continue }
                if (coreOk && evidence.controlsOk) { bad = 0; tried.clear(); continue }
                // Distinguish general network problems from an actually unsafe strategy.
                if (!evidence.controlsOk) {
                    val currentControl = DpiControlGate.verify(app, cfg, force = true)
                    if (!current(token) || !stamp.matches(evidenceStamp(app))) continue
                    if (currentControl.ok) {
                        synchronized(this) { if (current(token) && stamp.matches(evidenceStamp(app))) _state.update { it.copy(lastCheck = currentControl.message) } }
                        if (coreOk) { bad = 0; tried.clear(); continue }
                    } else if (currentControl.controls.isEmpty()) { bad = 0; continue }
                }
                // Every proposed replacement must pass a fresh independent control first.
                bad++
                if (bad < 2) continue
                bad = 0
                tried += (if (cfg.useSimple) cfg.simple.toLine() else cfg.line).trim()
                val next = DpiSearch.loadSavedForNetwork(app, cfg).firstOrNull { it.qualified && it.rounds >= 2 && it.line.trim() !in tried } ?: continue
                val candidate = cfg.copy(line = next.line, useSimple = false)
                val checked = DpiControlGate.verify(app, candidate, force = true)
                if (!checked.ok) { tried += next.line.trim(); continue }
                synchronized(this) { if (current(token) && stamp.matches(evidenceStamp(app))) switchLine(app, next.line) }
            }
        }, "dpi-watchdog")
        t.isDaemon = true
        watcher = t
        t.start()
    }

    /** Подхватывает сохранённые настройки на ходу: перезапускает процесс (без учёта в падениях). [countAsSwitch] — смена сделана автоматически. */
    @Synchronized
    fun reload(app: Context, countAsSwitch: Boolean = false): Boolean {
        val old = activeConfig ?: return false
        val fresh = DpiEvidence.reloadedSettings(old, DpiStore.load(app))
        if (!DpiControlGate.verified(app, fresh)) {
            _state.update { it.copy(lastCheck = "Новая стратегия не прошла текущий контроль; прежняя сохранена") }
            return false
        }
        activeConfig = fresh
        planned = true
        _state.update { it.copy(phase = DpiPhase.STARTING, gatewayTraffic = null, message = "Смена стратегии…", switches = it.switches + if (countAsSwitch) 1 else 0, line = fresh.effectiveLine(), lastCheck = "") }
        engine?.stop()
        return true
    }

    /** Автоматическая смена стратегии наблюдателем. */
    private fun switchLine(app: Context, line: String) {
        val before = DpiStore.load(app)
        val candidate = before.copy(line = line, useSimple = false)
        if (!DpiControlGate.verified(app, reloadCandidate(candidate))) return
        DpiStore.applyLine(app, line)
        if (!reload(app, true)) DpiStore.save(app, before)
    }

    @Synchronized fun reportTunnelCounters(values: LongArray?) {
        if (owner == "vpn" && running) _state.update { it.copy(tunnelCounters = DpiTunnelCounters.fromHev(values)) }
    }

    fun refreshLog() { engine?.let { e -> _state.update { it.copy(log = e.logLines) } } }

    @Synchronized
    fun stop() { stopLocked(); _state.value = DpiState(); owner = "" }

    /** Останавливает только если запускал [who] (цепочка Xray не должна гасить сервис пользователя). */
    @Synchronized
    fun stopIfOwner(who: String) { if (owner == who) {
        val error = _state.value.takeIf { it.phase == DpiPhase.ERROR }
        stopLocked(); _state.value = error ?: DpiState(); owner = ""
    } }

    private fun stopLocked() {
        stopping = true
        generation++
        engine?.stop(); engine = null
        supervisor?.interrupt(); supervisor = null
        watcher?.interrupt(); watcher = null
        trafficMonitor?.interrupt(); trafficMonitor = null
        activeConfig = null
    }

    /** Занят ли VPN-слот приложением «Контур» (Hosts/Xray), включая удержание защитой. */
    fun contourScopeVpnBusy(context: Context): Boolean {
        if (ms.contour.scope.vpn.session.VpnSessionManager.slot.busy(ms.contour.scope.vpn.session.VpnFamily.HOSTS)) return true
        val s = context.getSharedPreferences("hosts_manager_state", Context.MODE_PRIVATE).getString("lifecycleState", "OFF")
        return s == "ACTIVE" || s == "STARTING"
    }

    fun startService(context: Context, config: DpiConfig): Boolean = ms.contour.scope.vpn.session.VpnSessionManager.startDpi(context, config.isVpn)

    fun stopService(context: Context) { ms.contour.scope.vpn.session.VpnSessionManager.stopDpi(context) }

    /** Нужно ли системное разрешение VPN (null — не нужно или уже выдано). */
    fun vpnConsent(context: Context): Intent? = ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(context)
}

/** Цепочка внутри VPN «Контур»: Xray ходит наружу через byedpi. */
object DpiChain {
    private const val WHO = "xray-chain"

    /** Порт локального SOCKS5 byedpi или 0, если цепочка выключена/не запустилась. */
    @JvmStatic
    fun ensure(context: Context): Int {
        val cfg = DpiStore.load(context)
        if (!cfg.chainXray || !DpiEngine.available(context)) return 0
        if (DpiRuntime.running) return DpiRuntime.port
        return if (DpiRuntime.start(context, cfg.copy(mode = "chain"), WHO)) DpiRuntime.port else 0
    }

    @JvmStatic
    fun release() { DpiRuntime.stopIfOwner(WHO) }
}
