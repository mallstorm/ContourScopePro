package pro.sitescope.app.uce

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

enum class ConnectionState(val title: String) {
    DISCONNECTED("Отключено"), CONNECTING("Подключение"), AUTHENTICATING("Авторизация"), VERIFYING("Проверка трафика"),
    CONNECTED("Подключено"), DEGRADED("Нестабильно"), SWITCHING("Смена сервера"), RECONNECTING("Восстановление"),
    DISCONNECTING("Отключение"), FAILED("Ошибка")
}

/** Транспорт поднимает канал; [verify] обязан пропустить настоящий трафик именно через него. */
interface Transport {
    /** Запускает или переключает транспорт на сервер. */
    suspend fun start(server: ServerRecord)
    suspend fun verify(): CheckResult
    suspend fun stop()
}

data class ConnectionSnapshot(
    val state: ConnectionState = ConnectionState.DISCONNECTED, val mode: UceMode = UceMode.PROXY, val server: ServerRecord? = null,
    val connectedAt: Long = 0, val exitIp: String = "", val latencyMs: Long = -1, val message: String = "", val switches: List<String> = emptyList()
)

interface ConnectionHost {
    fun candidates(): List<ServerRecord>
    /** Повторная проверка кандидата перед переключением; null — проверить заранее невозможно (проверит сам транспорт). */
    suspend fun recheck(server: ServerRecord): CheckResult?
    fun networkAvailable(): Boolean
    fun record(server: ServerRecord, result: CheckResult)
    fun reserveChanged(ids: List<Long>)
    fun sessionStart(mode: UceMode, server: ServerRecord): Long
    fun sessionUpdate(id: Long, text: String, ended: Boolean)
    fun log(text: String)
}

data class ConnectionSettings(
    val rules: SelectionRules = SelectionRules(), val rotation: RotationMode = RotationMode.FAILOVER,
    val reserveSize: Int = ReservePool.DEFAULT_SIZE, val rotationMinutes: Int = 5, val failuresToSwitch: Int = 2
)

/** Единственный владелец подключения: все операции сериализованы, одновременные запросы не поднимают два транспорта. */
class ConnectionManager(
    private val host: ConnectionHost,
    private val transportFor: (UceMode) -> Transport,
    private val settings: () -> ConnectionSettings,
    private val limiter: SwitchLimiter = SwitchLimiter(),
    private val clock: () -> Long = System::currentTimeMillis
) {
    private val mutex = Mutex()
    private var transport: Transport? = null
    private var sessionId = 0L
    private var failures = 0
    private var switchedAt = 0L
    private val _state = MutableStateFlow(ConnectionSnapshot())
    val state: StateFlow<ConnectionSnapshot> = _state.asStateFlow()
    val transitions = ArrayList<ConnectionState>()

    private fun move(state: ConnectionState, message: String = "") {
        synchronized(transitions) { transitions += state; if (transitions.size > 200) transitions.removeAt(0) }
        _state.update { it.copy(state = state, message = message) }
        host.log(state.title + if (message.isEmpty()) "" else ": $message")
    }

    /** Ручное подключение к [server] либо автоматический выбор лучшего подходящего. */
    suspend fun connect(mode: UceMode, server: ServerRecord? = null): Boolean = mutex.withLock {
        require(mode != UceMode.SCANNER) { "Режим сканера не меняет маршрутизацию" }
        limiter.reset()
        val current = _state.value
        if (transport != null && current.mode != mode) release("смена режима")
        _state.update { it.copy(mode = mode) }
        if (server != null) {
            if (server.blocked) { move(ConnectionState.FAILED, "Сервер в чёрном списке"); return@withLock false }
            if (mode == UceMode.VPN && !SelectionRules.vpnCapable(server)) {
                move(ConnectionState.FAILED, "${server.protocol.title} не поддерживается в VPN-режиме"); return@withLock false
            }
            val ok = establish(mode, server, ConnectionState.CONNECTING)
            if (!ok) fail()
            ok
        } else {
            val ok = switchToCandidate(mode, ConnectionState.CONNECTING, exclude = 0)
            if (!ok) fail()
            ok
        }
    }

    private suspend fun fail() {
        val message = _state.value.message
        release(message)
        move(ConnectionState.FAILED, message.ifEmpty { "Не удалось подтвердить передачу трафика" })
    }

    private suspend fun establish(mode: UceMode, server: ServerRecord, first: ConnectionState): Boolean {
        _state.update { it.copy(server = server, connectedAt = 0, exitIp = "", latencyMs = -1) }
        move(first, server.endpoint)
        val active = transport ?: transportFor(mode).also { transport = it }
        if (sessionId != 0L) host.sessionUpdate(sessionId, "заменён", true)
        sessionId = host.sessionStart(mode, server)
        return try {
            if (server.hasSecret) move(ConnectionState.AUTHENTICATING, server.protocol.title)
            active.start(server)
            move(ConnectionState.VERIFYING, "Проверка реального трафика")
            val result = active.verify()
            if (result.outcome == Outcome.SUCCESS) {
                failures = 0; switchedAt = clock()
                host.record(server, result)
                _state.update { it.copy(connectedAt = clock(), exitIp = result.exitIp, latencyMs = result.latencyMs) }
                move(ConnectionState.CONNECTED, "")
                host.sessionUpdate(sessionId, "подключено · ${result.latencyMs} мс", false)
                refreshReserve(mode, server.id)
                true
            } else {
                host.record(server, result)
                host.sessionUpdate(sessionId, "отказ: ${result.reason}", true); sessionId = 0
                _state.update { it.copy(message = result.reason) }
                false
            }
        } catch (e: CancellationException) {
            runCatching { active.stop() }; transport = null
            _state.update { it.copy(state = ConnectionState.DISCONNECTED) }
            throw e
        } catch (e: Exception) {
            val reason = e.message ?: e.javaClass.simpleName
            host.sessionUpdate(sessionId, "ошибка: $reason", true); sessionId = 0
            _state.update { it.copy(message = reason) }
            false
        }
    }

    private fun refreshReserve(mode: UceMode, activeId: Long): List<ServerRecord> {
        val s = settings()
        val pool = ReservePool.build(host.candidates(), s.rules, mode, s.reserveSize, activeId)
        host.reserveChanged(pool.map { it.id })
        return pool
    }

    private suspend fun switchToCandidate(mode: UceMode, step: ConnectionState, exclude: Long): Boolean {
        val tried = HashSet<Long>()
        var attempts = 0
        for (candidate in refreshReserve(mode, exclude)) {
            if (attempts >= 4) break
            if (!tried.add(candidate.id)) continue
            val check = host.recheck(candidate)
            if (check != null && check.outcome != Outcome.SUCCESS) { host.record(candidate, check); continue }
            if (limiter.waitMs() > 0 && attempts > 0) break
            limiter.attempt(); attempts++
            if (establish(mode, candidate, step)) { limiter.success(); return true }
            limiter.failure()
        }
        _state.update { it.copy(message = if (attempts == 0) "Нет подходящих проверенных серверов в резерве" else it.message) }
        return false
    }

    /** Ручная смена сервера. */
    suspend fun next(): Boolean = mutex.withLock {
        val current = _state.value
        if (transport == null) return@withLock false
        val ok = switchToCandidate(current.mode, ConnectionState.SWITCHING, current.server?.id ?: 0)
        if (ok) note("вручную", current.server) else if (_state.value.state != ConnectionState.CONNECTED) move(ConnectionState.DEGRADED, _state.value.message)
        ok
    }

    private fun note(reason: String, from: ServerRecord?) {
        val line = "${from?.endpoint ?: "—"} → ${_state.value.server?.endpoint} ($reason)"
        _state.update { it.copy(switches = (listOf(line) + it.switches).take(30)) }
    }

    /** Один такт наблюдения: вызывается каждые 30–60 секунд и после смены сети. */
    suspend fun healthTick() = mutex.withLock {
        val active = transport ?: return@withLock
        val current = _state.value
        val server = current.server ?: return@withLock
        if (current.state == ConnectionState.DISCONNECTED) return@withLock
        if (!host.networkAvailable()) { move(ConnectionState.RECONNECTING, "Нет базовой сети; серверы не считаются отказавшими"); return@withLock }
        val result = try { active.verify() } catch (e: CancellationException) { throw e }
            catch (e: Exception) { CheckResult(Outcome.FAILURE, reason = e.message ?: e.javaClass.simpleName) }
        if (result.outcome == Outcome.SUCCESS) {
            failures = 0; host.record(server, result)
            _state.update { it.copy(latencyMs = result.latencyMs, exitIp = result.exitIp.ifEmpty { it.exitIp }, connectedAt = if (it.connectedAt == 0L) clock() else it.connectedAt) }
            if (current.state != ConnectionState.CONNECTED) move(ConnectionState.CONNECTED)
            timedSwitch(current)
            return@withLock
        }
        if (result.outcome == Outcome.INCONCLUSIVE) { move(ConnectionState.DEGRADED, result.reason); return@withLock }
        failures++
        host.record(server, result)
        val s = settings()
        if (failures < s.failuresToSwitch) { move(ConnectionState.DEGRADED, result.reason); return@withLock }
        if (s.rotation == RotationMode.MANUAL) {
            // Без автозамены пробуем восстановить тот же сервер, когда это позволяет ограничитель.
            if (limiter.waitMs() == 0L) { limiter.attempt(); if (establish(current.mode, server, ConnectionState.RECONNECTING)) limiter.success() else { limiter.failure(); move(ConnectionState.DEGRADED, result.reason) } }
            else move(ConnectionState.DEGRADED, result.reason)
            return@withLock
        }
        val wait = limiter.waitMs()
        if (wait > 0) { move(ConnectionState.DEGRADED, "Пауза перед следующим переключением: ${wait / 1000} с"); return@withLock }
        host.log("Отказ активного сервера: ${result.reason}")
        move(ConnectionState.SWITCHING, "Соединение временно отсутствует")
        if (switchToCandidate(current.mode, ConnectionState.SWITCHING, server.id)) note("отказ: ${result.reason}", server)
        else { limiter.failure(); move(ConnectionState.DEGRADED, "Замена не найдена: ${_state.value.message}") }
    }

    private suspend fun timedSwitch(before: ConnectionSnapshot) {
        val s = settings()
        val server = before.server ?: return
        val due = when (s.rotation) {
            RotationMode.TIMED -> clock() - switchedAt >= s.rotationMinutes.coerceIn(1, 1440) * 60_000L
            RotationMode.AUTO_BEST -> clock() - switchedAt >= 15 * 60_000L
            else -> false
        }
        if (!due || limiter.waitMs() > 0) return
        if (s.rotation == RotationMode.AUTO_BEST) {
            val best = ReservePool.build(host.candidates(), s.rules, before.mode, s.reserveSize, server.id).firstOrNull()
            val currentScore = host.candidates().firstOrNull { it.id == server.id }?.score ?: server.score
            switchedAt = clock()
            if (best == null || best.score < currentScore + 15) return
        }
        if (switchToCandidate(before.mode, ConnectionState.SWITCHING, server.id)) note(s.rotation.title, server)
        else if (!establish(before.mode, server, ConnectionState.RECONNECTING)) move(ConnectionState.DEGRADED, "Не удалось вернуться на прежний сервер")
    }

    suspend fun disconnect() = mutex.withLock {
        if (transport == null) { move(ConnectionState.DISCONNECTED); return@withLock }
        move(ConnectionState.DISCONNECTING)
        release("отключено пользователем")
        _state.update { it.copy(server = null, connectedAt = 0, exitIp = "", latencyMs = -1) }
        move(ConnectionState.DISCONNECTED)
    }

    private suspend fun release(reason: String) {
        runCatching { transport?.stop() }
        transport = null; failures = 0
        if (sessionId != 0L) { host.sessionUpdate(sessionId, reason.ifEmpty { "завершено" }, true); sessionId = 0 }
    }
}
