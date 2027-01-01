package ms.contour.scope.uce

import ms.contour.scope.network.AddressGuard
import android.content.Context
import android.content.Intent
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.runInterruptible
import libv2ray.CoreCallbackHandler
import libv2ray.CoreController
import libv2ray.Libv2ray
import org.json.JSONObject
import ms.contour.scope.HostsVpnService
import ms.contour.scope.XrayAssets
import ms.contour.scope.XrayConfigBuilder
import ms.contour.scope.XrayProfileStore
import ms.contour.scope.keys.SingBoxConfig
import ms.contour.scope.keys.SingBoxValidator
import ms.contour.scope.keys.XrayKeyValidator
import java.io.File
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.TimeoutException
import java.util.concurrent.atomic.AtomicInteger

/** Проверка VPN-профиля существующими движками в изолированном режиме. */
class AndroidEngineProbe(private val context: Context) : EngineProbe {
    private val pool = Executors.newCachedThreadPool { r -> Thread(r, "uce-xray-probe").apply { isDaemon = true } }
    private val hung = AtomicInteger()

    override fun probe(server: ServerRecord, timeoutMs: Int): EngineProof {
        if (server.link.isEmpty()) return EngineProof(false, true, -1, "Секрет профиля недоступен (Keystore)")
        if (CloudWarp.isProfile(server)) {
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as android.net.ConnectivityManager
            if (cm.getNetworkCapabilities(cm.activeNetwork)?.hasTransport(android.net.NetworkCapabilities.TRANSPORT_VPN) == true)
                return EngineProof(false,true,-1,"Выключите VPN перед изолированной проверкой WARP")
            val local = EngineSocks(context, temporary = true)
            try {
                val password = java.util.UUID.randomUUID().toString()
                local.start(server,"warp",password)
                val started = System.nanoTime()
                val trace = CloudWarp.verify(Upstream(Protocol.SOCKS5,"127.0.0.1",local.port,"warp",password),timeoutMs.coerceIn(2000,12000))
                    ?: return EngineProof(false,false,-1,"Выход Cloudflare WARP не подтверждён")
                return EngineProof(true,false,(System.nanoTime()-started)/1_000_000,"WARP подтверждён · ${trace.ip}")
            } catch (e: InterruptedException) { Thread.currentThread().interrupt(); return EngineProof(false,true,-1,"Проверка отменена") }
            catch (_: Exception) { return EngineProof(false,true,-1,"Не удалось запустить профиль WARP") }
            finally { local.stop() }
        }
        val result: XrayKeyValidator.Result = when (server.engine) {
            Engine.SINGBOX -> SingBoxValidator.check(context, server.link, timeoutMs)
            Engine.XRAY -> {
                if (hung.get() >= 8) return EngineProof(false, true, -1, "Нативная проверка Xray зависла — перезапустите приложение")
                val future = pool.submit(Callable { XrayKeyValidator.checkNativeDelay(context, server.link) })
                try { future.get(20, TimeUnit.SECONDS) } catch (e: TimeoutException) {
                    future.cancel(true); hung.incrementAndGet(); return EngineProof(false, true, -1, "Таймаут проверки Xray")
                } catch (e: InterruptedException) { future.cancel(true); throw e }
            }
            Engine.NATIVE -> return EngineProof(false, true, -1, "Классический прокси проверяется встроенным клиентом")
        }
        return EngineProof(result.status == XrayKeyValidator.VERIFIED, result.status == XrayKeyValidator.INCONCLUSIVE, result.delayMs, result.reason)
    }
}

/** A new local-only Xray controller, never the active VPN controller. */
internal fun newPrivateXrayController(context: Context): CoreController {
    XrayAssets.prepare(context)
    return Libv2ray.newCoreController(object : CoreCallbackHandler {
        override fun onEmitStatus(code: Long, status: String?): Long = 0
        override fun startup(): Long = 0
        override fun shutdown(): Long = 0
    })
}

/** Локальный SOCKS движка для режима прокси. Системную маршрутизацию не меняет. */
internal class EngineSocks(private val context: Context, private val temporary: Boolean = false) {
    var port = 0; private set
    private var process: Process? = null
    private var masque: CloudMasque.Runtime? = null
    val transport: String get() = masque?.mode.orEmpty()
    private var controller: CoreController? = null
    private var config: File? = null
    private var temporaryLog: File? = null

    fun start(server: ServerRecord, user: String = "", password: String = "") {
        check(!ms.contour.scope.vpn.session.VpnSessionManager.temporaryCoreBusy()) { "Идёт разовая регистрация WARP" }
        stop()
        check(!VpnState.read(context).active) { "Остановите VPN «Контур»: движок занят VPN-подключением" }
        if(CloudMasque.isProfile(server)) {
            masque=CloudMasque.start(context,server,user,password)
            port=requireNotNull(masque).port
            return
        }
        port = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }
        if (server.engine == Engine.SINGBOX) {
            val executable = File(context.applicationInfo.nativeLibraryDir, "libsingbox_exec.so")
            check(executable.canExecute()) { "Движок sing-box отсутствует в APK" }
            val file = File.createTempFile("uce-singbox-", ".json", context.cacheDir)
            config = file
            file.writeText(SingBoxConfig.build(server.link, port, user, password))
            val log = if (temporary) File.createTempFile("uce-speed-", ".log", context.cacheDir).also { temporaryLog = it }
                else File(context.cacheDir, "uce-singbox.log")
            process = ProcessBuilder(executable.absolutePath, "run", "-c", file.absolutePath)
                .redirectErrorStream(true).redirectOutput(log).start()
        } else {
            XrayAssets.prepare(context)
            val json = JSONObject(XrayConfigBuilder.build(server.link, null).json)
            json.getJSONArray("inbounds").getJSONObject(0).put("port", port).put("listen", "127.0.0.1")
            val core = Libv2ray.newCoreController(object : CoreCallbackHandler {
                override fun onEmitStatus(code: Long, status: String?): Long = 0
                override fun startup(): Long = 0
                override fun shutdown(): Long = 0
            })
            controller = core
            core.startLoop(json.toString(), 0)
            check(core.isRunning) { "Xray-core отклонил конфигурацию" }
        }
        val deadline = System.currentTimeMillis() + 8_000
        while (System.currentTimeMillis() < deadline) {
            check(process?.isAlive != false) { "sing-box завершился при запуске" }
            try { Socket().use { it.connect(InetSocketAddress("127.0.0.1", port), 300) }; return } catch (_: Exception) { Thread.sleep(150) }
        }
        stop(); error("Локальный SOCKS движка не запустился")
    }

    val alive: Boolean get() = masque?.alive ?: process?.isAlive ?: (controller?.isRunning == true)

    fun stop() {
        masque?.stop(); masque=null
        process?.destroyForcibly(); process = null
        runCatching { controller?.stopLoop() }; controller = null
        config?.delete(); config = null
        temporaryLog?.delete(); temporaryLog = null
    }
}

/** Режим локального шлюза: адрес и порты неизменны, меняется только внешний сервер. */
class ProxyTransport(
    private val context: Context,
    private val gatewayConfig: () -> GatewayConfig,
    private val targets: TargetManager,
    private val onGateway: (LocalGateway?) -> Unit
) : Transport {
    private var gateway: LocalGateway? = null
    private val engine = EngineSocks(context)
    private var server: ServerRecord? = null

    override suspend fun start(server: ServerRecord) = runInterruptible(Dispatchers.IO) {
        val active = gateway ?: LocalGateway(gatewayConfig()).also { it.start(); gateway = it; onGateway(it) }
        active.upstream = null
        this.server = server
        if (server.engine == Engine.NATIVE) {
            engine.stop()
            val address = AddressGuard.resolve(server.host, server.userProvided)
            active.upstream = Upstream.fromLink(server.link, address)
        } else {
            val user=if(CloudMasque.isProfile(server)) "warp" else ""
            val password=if(user.isNotEmpty()) java.util.UUID.randomUUID().toString() else ""
            engine.start(server,user,password)
            active.upstream = Upstream(Protocol.SOCKS5, "127.0.0.1", engine.port,user,password)
        }
    }

    /** Проверка идёт через сам локальный шлюз — ровно тем путём, которым пойдут приложения. */
    override suspend fun verify(): CheckResult = runInterruptible(Dispatchers.IO) {
        val active = gateway ?: return@runInterruptible CheckResult(Outcome.FAILURE, reason = "Шлюз остановлен")
        val current = server ?: return@runInterruptible CheckResult(Outcome.FAILURE, reason = "Сервер не выбран")
        if (current.engine != Engine.NATIVE && !engine.alive) return@runInterruptible CheckResult(Outcome.FAILURE, reason = "Транспортный движок остановился")
        val config = gatewayConfig()
        val local = Upstream(Protocol.SOCKS5, "127.0.0.1", active.socksPort, config.user, config.password)
        if (CloudWarp.isProfile(current)) {
            val start = System.nanoTime()
            val trace = CloudWarp.verify(local)
                ?: return@runInterruptible CheckResult(Outcome.FAILURE,reason = "WARP не подтверждён",https = false)
            return@runInterruptible CheckResult(Outcome.SUCCESS,(System.nanoTime()-start)/1_000_000,
                https = true,exitIp = trace.ip,country = trace.country)
        }
        var reason = "Нет ответа"
        for (target in targets.pick(TargetCategory.CONNECTIVITY, 2)) {
            val started = System.nanoTime()
            try {
                val response = ProxyClient.fetch(local, target.url, 8_000)
                if (response.code == target.expectCode) {
                    val latency = (System.nanoTime() - started) / 1_000_000
                    val exit = targets.pick(TargetCategory.EXIT_IP, 1).firstOrNull()?.let { t ->
                        runCatching { TargetManager.parseExit(ProxyClient.fetch(local, t.url, 6_000).body) }.getOrNull()
                    }
                    return@runInterruptible CheckResult(Outcome.SUCCESS, latency, https = true, exitIp = exit?.first.orEmpty(), country = exit?.second.orEmpty())
                }
                reason = "Контрольный ресурс вернул ${response.code}"
            } catch (e: java.io.IOException) { reason = e.message ?: reason }
        }
        CheckResult(Outcome.FAILURE, reason = reason, https = false)
    }

    override suspend fun stop() {
        engine.stop(); gateway?.stop(); gateway = null; server = null; onGateway(null)
    }
}

/** Состояние существующего HostsVpnService. «Подтверждено» ставит только успешная проверка трафика сервисом. */
data class VpnState(val active: Boolean, val starting: Boolean, val failed: Boolean, val message: String, val verifiedId: String, val verifiedAt: Long, val delayMs: Long) {
    companion object {
        fun read(context: Context): VpnState {
            val p = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
            val state = p.getString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_OFF)
            return VpnState(state == HostsVpnService.STATE_ACTIVE, state == HostsVpnService.STATE_STARTING, state == HostsVpnService.STATE_ERROR,
                p.getString("message", "").orEmpty(), p.getString("uceVerifiedId", "").orEmpty(), p.getLong("uceVerifiedAt", 0), p.getLong("uceVerifiedDelay", -1))
        }
    }
}

/** Confirmed UCE endpoint only, never an arbitrary Android VPN. */
internal fun verifiedUceSocksPort(context: Context): Int {
    if (!ms.contour.scope.vpn.session.VpnSessionManager.uceOwnsHostSession()) return 0
    val p = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
    val verified = p.getString("uceVerifiedId", "").orEmpty()
    if (verified.isBlank() || verified != p.getString("profileId", "") ||
        p.getString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_OFF) != HostsVpnService.STATE_ACTIVE) return 0
    return when (p.getString("mode", "")) {
        HostsVpnService.MODE_XRAY -> XrayConfigBuilder.SOCKS_PORT
        HostsVpnService.MODE_SINGBOX -> p.getInt("uceSingboxPort", 0)
        else -> 0
    }
}

/** VPN-режим расширяет существующий HostsVpnService; второй VPN-сервис не создаётся. */
class VpnTransport(private val context: Context, private val relayFactory: () -> VpnRelay) : Transport {
    private var relay: VpnRelay? = null
    private var expected = ""
    private var cloudWarp = false
    private var startedAt = 0L
    private var xray = false
    private var sessionTicket = 0L

    override suspend fun start(server: ServerRecord) {
        check(ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(context) == null) { "Нет разрешения Android VPN: подключитесь из центра подключений" }
        sessionTicket = ms.contour.scope.vpn.session.VpnSessionManager.reserveHosts(if (server.engine == Engine.SINGBOX) HostsVpnService.MODE_SINGBOX else HostsVpnService.MODE_XRAY, "uce")
        val prefs = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
        val mode: String
        var singBoxId: String? = null
        cloudWarp = CloudWarp.isProfile(server)
        startedAt = System.currentTimeMillis()
        prefs.edit().remove("uceVerifiedId").remove("uceVerifiedAt").apply()
        if (server.engine == Engine.SINGBOX) {
            xray = false; expected = "uce:" + server.id
            mode = HostsVpnService.MODE_SINGBOX; singBoxId = expected
        } else {
            xray = true
            val link = when {
                SelectionRules.needsRelay(server.protocol) -> {
                    val address = runInterruptible(Dispatchers.IO) { AddressGuard.resolve(server.host, server.userProvided) }
                    (relay ?: relayFactory().also { relay = it }).start(Upstream.fromLink(server.link, address))
                }
                server.protocol == Protocol.HTTP -> "httpproxy://" + server.link.substringAfter("://")
                else -> server.link
            }
            val store = XrayProfileStore(context)
            val profile = store.importFromCatalogue(link, BooleanArray(1))
            store.select(profile.id)
            expected = profile.id
            mode = HostsVpnService.MODE_XRAY
        }
        sessionTicket = ms.contour.scope.vpn.session.VpnSessionManager.startHosts(context, mode, singBoxId, "uce", direct = false)
    }

    override suspend fun verify(): CheckResult {
        val deadline = System.currentTimeMillis() + 45_000
        while (System.currentTimeMillis() < deadline) {
            if (!ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(sessionTicket))
                return CheckResult(Outcome.INCONCLUSIVE, reason = "VPN-сеанс передан другому владельцу")
            val state = VpnState.read(context)
            if (state.active && state.verifiedId == expected && state.verifiedAt >= startedAt) {
                // Первый такт использует подтверждение запуска, следующие выполняют новую проверку трафика.
                if (!cloudWarp && System.currentTimeMillis() - state.verifiedAt < 15_000) return CheckResult(Outcome.SUCCESS, state.delayMs, https = true)
                return runInterruptible(Dispatchers.IO) { liveProbe() }
            }
            if (state.failed || (!state.active && !state.starting && System.currentTimeMillis() - startedAt > 8_000))
                return CheckResult(Outcome.FAILURE, reason = state.message.ifEmpty { "VPN не запустился" })
            if (state.active && System.currentTimeMillis() - startedAt > 30_000)
                return CheckResult(Outcome.FAILURE, reason = "TUN поднят, но трафик не подтверждён: " + state.message)
            delay(500)
        }
        return CheckResult(Outcome.FAILURE, reason = "Передача трафика через VPN не подтверждена")
    }

    /** «Контур» включён в собственный VPN не всегда, поэтому проверка идёт через локальный SOCKS работающего движка. */
    private fun liveProbe(): CheckResult {
        if (!ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(sessionTicket)) return CheckResult(Outcome.INCONCLUSIVE, reason = "VPN-сеанс изменён")
        val state = VpnState.read(context)
        if (!state.active) return CheckResult(Outcome.FAILURE, reason = state.message.ifEmpty { "VPN остановлен" })
        val port = if (xray) XrayConfigBuilder.SOCKS_PORT
            else context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE).getInt("uceSingboxPort", 0)
        if (port <= 0) return CheckResult(Outcome.INCONCLUSIVE, reason = "Порт проверки движка неизвестен")
        val local = Upstream(Protocol.SOCKS5, "127.0.0.1", port)
        if (cloudWarp) {
            val start = System.nanoTime()
            val trace = CloudWarp.verify(local) ?: return CheckResult(Outcome.FAILURE,reason="WARP не подтверждён")
            return CheckResult(Outcome.SUCCESS,(System.nanoTime()-start)/1_000_000,https=true,exitIp=trace.ip,country=trace.country)
        }
        var reason = "Нет ответа через VPN"
        for (target in TargetManager.BUILT_IN.filter { it.category == TargetCategory.CONNECTIVITY }) {
            val started = System.nanoTime()
            try {
                val response = ProxyClient.fetch(local, target.url, 8_000)
                if (response.code == target.expectCode) return CheckResult(Outcome.SUCCESS, (System.nanoTime() - started) / 1_000_000, https = true)
            } catch (e: java.io.IOException) { reason = e.message ?: reason }
        }
        return CheckResult(Outcome.FAILURE, reason = reason)
    }

    override suspend fun stop() {
        ms.contour.scope.vpn.session.VpnSessionManager.stopHosts(context, sessionTicket)
        sessionTicket = 0L
        relay?.stop(); relay = null
    }
}
