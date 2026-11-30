package pro.sitescope.app.uce

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.net.VpnService
import android.os.Build
import android.os.ParcelFileDescriptor
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import libv2ray.CoreCallbackHandler
import libv2ray.CoreController
import libv2ray.Libv2ray
import pro.sitescope.app.VpnNetworkCoordinator
import pro.sitescope.app.XrayAssets
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID
import java.util.concurrent.Executors

enum class AppRoutesPhase(val title: String) { OFF("Выключено"), STARTING("Запускается"), ON("Работает"), ERROR("Ошибка") }

data class AppTraffic(val connections: Int = 0, val up: Long = 0, val down: Long = 0)

data class AppRoutesState(
    val phase: AppRoutesPhase = AppRoutesPhase.OFF,
    val message: String = "",
    val traffic: Map<String, AppTraffic> = emptyMap(),
    /** Соединения, приложение которых Android не назвал: они блокируются. */
    val unknown: Int = 0,
    /** Карточки, с которыми запущен туннель: по ним видно, есть ли неприменённые изменения. */
    val applied: String = "",
    /** Результат самопроверки выхода внутри работающего туннеля, по приложениям. */
    val checks: Map<String, String> = emptyMap(),
    /** IP телефона без туннеля: SiteScope в этот VPN не входит. */
    val directIp: String = ""
)

/** VPN, в котором каждое приложение идёт через свой сервер. Один туннель Android, несколько выходов Xray. */
class AppRouteService : VpnService() {
    private val worker = Executors.newSingleThreadExecutor()
    @Volatile private var tun: ParcelFileDescriptor? = null
    private var core: CoreController? = null
    private var poller: Thread? = null
    private var selfTest: Thread? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_START) {
            foreground("Запуск маршрутов по приложениям")
            _state.value = AppRoutesState(AppRoutesPhase.STARTING)
            worker.execute {
                try { open() } catch (e: Throwable) {
                    shutdown()
                    _state.value = AppRoutesState(AppRoutesPhase.ERROR, e.message ?: e.javaClass.simpleName)
                    note("Ошибка запуска: ${_state.value.message}")
                    stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
                }
            }
        } else worker.execute { finish("") }
        return START_NOT_STICKY
    }

    private fun open() {
        shutdown()
        check(Build.VERSION.SDK_INT >= 29) { "Маршруты по приложениям работают с Android 10" }
        val engine = UceEngine.get(this)
        val routes = AppRoutes.load(engine.db).filter { it.enabled && it.serverId > 0 }
        check(routes.isNotEmpty()) { "Нет ни одной включённой карточки с сервером" }

        val uidPackage = HashMap<Int, MutableList<String>>()
        val byServer = LinkedHashMap<Long, MutableList<Pair<AppRoute, Int>>>()
        routes.forEach { route ->
            val uid = try { packageManager.getPackageUid(route.pkg, 0) }
                catch (e: android.content.pm.PackageManager.NameNotFoundException) { error("Приложение «${route.label}» не установлено") }
            uidPackage.getOrPut(uid) { mutableListOf() } += route.pkg
            byServer.getOrPut(route.serverId) { mutableListOf() } += route to uid
        }
        val exitPackages = LinkedHashMap<String, List<String>>()
        val exits = byServer.entries.mapIndexed { index, (serverId, members) ->
            val server = engine.server(serverId) ?: error("Сервер карточки «${members.first().first.label}» удалён из базы")
            check(!server.blocked) { "Сервер карточки «${members.first().first.label}» в чёрном списке" }
            // Адрес из публичного списка не должен вести внутрь устройства или локальной сети.
            val address = AddressGuard.resolve(server.host, server.userProvided)
            val tag = "app-exit-$index"
            exitPackages[tag] = members.map { it.first.pkg }
            AppExit(tag, AppRouteConfig.outbound(server, if (server.engine == Engine.NATIVE) address else null), members.map { it.second }.distinct(), server.latencyMs.toLong())
        }
        val probes = exits.map { AppProbe(freePort(), "probe", UUID.randomUUID().toString()) }
        val config = AppRouteConfig.build(exits, probes, "warning")
        synchronized(events) { events.clear() }
        note("Запуск: " + exits.indices.joinToString { i -> exitPackages["app-exit-$i"].orEmpty().joinToString("+") + " → " + exits[i].outbound.optString("protocol") })

        // Чужой или другой собственный VPN не заменяется молча: пользователь выключает его сам.
        val deadline = System.currentTimeMillis() + 4000
        while (VpnNetworkCoordinator.snapshot(this).vpnPresent && System.currentTimeMillis() < deadline) Thread.sleep(200)
        check(!VpnNetworkCoordinator.snapshot(this).vpnPresent) { "Сначала выключите другой VPN (в том числе VPN SiteScope и защиту от утечки)" }

        val builder = Builder().setSession("SiteScope · приложения").setMtu(AppRouteConfig.MTU)
            .addAddress("10.10.16.1", 30).addRoute("0.0.0.0", 0).addDnsServer(AppRouteConfig.VPN_DNS)
            .addAddress("fc00::10:10:16:1", 126).addRoute("::", 0)
        // В туннель входят только приложения из карточек; SiteScope и остальные идут напрямую.
        routes.forEach { builder.addAllowedApplication(it.pkg) }
        val descriptor = builder.establish() ?: error("Android не создал VPN. Разрешите VPN и повторите")
        tun = descriptor

        XrayAssets.prepare(this)
        val controller = Libv2ray.newCoreController(object : CoreCallbackHandler {
            override fun onEmitStatus(code: Long, status: String?): Long = 0
            override fun startup(): Long = 0
            override fun shutdown(): Long = 0
        })
        core = controller
        val connectivity = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val seen = object : LinkedHashMap<String, Int>(64, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Int>) = size > 2048
        }
        controller.registerProcessFinder(object : libv2ray.ProcessFinder {
            override fun findProcessByConnection(network: String?, sourceIp: String?, sourcePort: Long, destinationIp: String?, destinationPort: Long): Long {
                val udp = network.orEmpty().startsWith("udp", true)
                val key = "$udp $sourceIp $sourcePort $destinationIp $destinationPort"
                synchronized(seen) { seen[key] }?.let { return it.toLong() }
                if (Build.VERSION.SDK_INT < 29) return -1
                val uid = try {
                    connectivity.getConnectionOwnerUid(if (udp) 17 else 6,
                        InetSocketAddress(sourceIp, sourcePort.toInt()), InetSocketAddress(destinationIp, destinationPort.toInt()))
                } catch (e: Exception) { -1 }
                // Правила спрашивают приложение несколько раз: соединение учитывается один раз.
                val first = synchronized(seen) { seen.put(key, uid) == null }
                if (first && destinationPort != 53L) {
                    val packages = uidPackage[uid]
                    count(packages)
                    val who = packages?.joinToString("+") ?: "не опознано uid=$uid ${runCatching { packageManager.getPackagesForUid(uid)?.take(3)?.joinToString() }.getOrNull().orEmpty()}"
                    note("$who ${if (udp) "udp" else "tcp"} $destinationIp:$destinationPort")
                }
                return uid.toLong()
            }
        })
        controller.startLoop(config, descriptor.fd)
        check(controller.isRunning) { "Xray не принял конфигурацию маршрутов" }
        running = true
        _state.update { it.copy(phase = AppRoutesPhase.ON, message = "Приложений: ${routes.size}, серверов: ${exits.size}",
            applied = AppRoutes.encode(AppRoutes.load(engine.db))) }
        foreground("Приложений: ${routes.size} · серверов: ${exits.size}")

        selfTest = Thread({ selfTest(probes, exits.indices.map { exitPackages["app-exit-$it"].orEmpty() }) }, "SiteScopeAppRouteSelfTest").also { it.start() }

        poller = Thread({
            try {
                while (!Thread.currentThread().isInterrupted) {
                    Thread.sleep(2000)
                    exitPackages.forEach { (tag, packages) ->
                        // Счётчики Xray отдаются приращениями. Если сервер общий, объём общий для его приложений.
                        val up = controller.queryStats(tag, "uplink")
                        val down = controller.queryStats(tag, "downlink")
                        if (up > 0 || down > 0) _state.update { s -> s.copy(traffic = s.traffic + packages.associateWith { p ->
                            val old = s.traffic[p] ?: AppTraffic()
                            old.copy(up = old.up + up, down = old.down + down)
                        }) }
                    }
                }
            } catch (_: InterruptedException) { }
        }, "SiteScopeAppRouteStats").also { it.start() }
    }

    /** Каждый выход проверяется через работающее ядро: тем же сервером, которым пойдёт приложение. */
    private fun selfTest(probes: List<AppProbe>, packages: List<List<String>>) {
        val current = Thread.currentThread()
        fun publish(names: List<String>, text: String) {
            if (!current.isInterrupted) _state.update { s -> s.copy(checks = s.checks + names.associateWith { text }) }
        }
        packages.forEach { publish(it, "Проверяю сервер в туннеле…") }
        val targets = TargetManager.BUILT_IN.filter { it.category == TargetCategory.EXIT_IP }
        fun exitIp(via: Upstream?): Pair<Pair<String, String>?, String> {
            var reason = "нет ответа"
            for (target in targets) {
                if (current.isInterrupted) break
                try {
                    val response = ProxyClient.fetch(via, target.url, 8000)
                    val parsed = if (response.code == 200) TargetManager.parseExit(response.body) else null
                    if (parsed != null) return parsed to ""
                    reason = "ответ ${response.code}"
                } catch (e: Exception) { reason = e.message ?: e.javaClass.simpleName }
            }
            return null to reason
        }
        val direct = exitIp(null).first?.first.orEmpty()
        if (!current.isInterrupted) _state.update { it.copy(directIp = direct) }
        note("Прямой IP без туннеля: ${direct.ifEmpty { "не определён" }}")
        probes.forEachIndexed { i, probe ->
            if (current.isInterrupted) return
            val via = Upstream(Protocol.SOCKS5, "127.0.0.1", probe.port, probe.user, probe.password)
            val started = System.nanoTime()
            val (found, reason) = exitIp(via)
            val took = (System.nanoTime() - started) / 1_000_000
            // Достаточно любого HTTP-ответа: проверяется, пропускает ли сервер соединение с DNS.
            val dns = try { ProxyClient.fetch(via, AppRouteConfig.dnsUrl(i), 8000); "DNS доступен" }
                catch (e: Exception) { "DNS через сервер недоступен: ${e.message ?: e.javaClass.simpleName}" }
            val text = (if (found != null) "Сервер в туннеле отвечает за $took мс: выход ${found.first} ${found.second}".trim()
                else "Сервер в туннеле не отвечает: $reason") + " · " + dns
            publish(packages.getOrElse(i) { emptyList() }, text)
            note("Выход $i (${packages.getOrElse(i) { emptyList() }.joinToString("+")}): $text")
        }
    }

    private fun freePort() = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }

    private fun count(packages: List<String>?) = _state.update { s ->
        if (packages == null) s.copy(unknown = s.unknown + 1)
        else s.copy(traffic = s.traffic + packages.associateWith { p ->
            val old = s.traffic[p] ?: AppTraffic()
            old.copy(connections = old.connections + 1)
        })
    }

    private fun shutdown() {
        running = false
        selfTest?.interrupt(); selfTest = null
        poller?.interrupt(); poller?.join(1000); poller = null
        core?.let { c -> runCatching { if (c.isRunning) c.stopLoop() }; runCatching { c.registerProcessFinder(null) } }
        core = null
        runCatching { tun?.close() }; tun = null
    }

    private fun finish(message: String) {
        shutdown()
        _state.value = AppRoutesState(AppRoutesPhase.OFF, message)
        stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
    }

    private fun foreground(text: String) {
        val manager = getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "Маршруты по приложениям", NotificationManager.IMPORTANCE_LOW))
        val stop = PendingIntent.getService(this, 1, Intent(this, AppRouteService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE)
        startForeground(NOTIFICATION, Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.ic_lock_lock)
            .setContentTitle("SiteScope · маршруты по приложениям").setContentText(text).setOngoing(true)
            .addAction(Notification.Action.Builder(null, "Выключить", stop).build()).build())
    }

    override fun onRevoke() { worker.execute { finish("VPN отключён системой") } }

    override fun onDestroy() {
        worker.execute {
            shutdown()
            if (_state.value.phase == AppRoutesPhase.ON || _state.value.phase == AppRoutesPhase.STARTING) _state.value = AppRoutesState()
        }
        worker.shutdown()
        super.onDestroy()
    }

    companion object {
        const val ACTION_START = "pro.sitescope.app.approutes.START"
        const val ACTION_STOP = "pro.sitescope.app.approutes.STOP"
        private const val CHANNEL = "sitescope.approutes"
        private const val NOTIFICATION = 4871
        private val _state = MutableStateFlow(AppRoutesState())
        val state = _state.asStateFlow()
        @Volatile private var running = false

        private val events = ArrayDeque<String>()
        private fun note(text: String) {
            val line = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date()) + " " + text.take(300)
            synchronized(events) { events.addLast(line); while (events.size > 200) events.removeFirst() }
        }
        fun journal(): List<String> = synchronized(events) { events.toList() }

        val active: Boolean get() = running || _state.value.phase == AppRoutesPhase.STARTING

        fun start(context: Context) = context.startForegroundService(Intent(context, AppRouteService::class.java).setAction(ACTION_START))

        /** Вызывается и другими VPN-режимами SiteScope: системный VPN у Android один. */
        @JvmStatic fun stop(context: Context) {
            if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(ACTION_STOP))
        }
    }
}
