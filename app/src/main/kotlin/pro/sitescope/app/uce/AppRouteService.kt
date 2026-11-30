package pro.sitescope.app.uce

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.ConnectivityManager
import android.net.VpnService
import android.os.Build
import android.os.ParcelFileDescriptor
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.runBlocking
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
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit

enum class AppRoutesPhase(val title: String) { OFF("Выключено"), STARTING("Запускается"), ON("Работает"), BLOCKED("Сеть приложений закрыта"), ERROR("Ошибка") }

/** Состояние сервера, которым карточка пользуется сейчас. ok = null — ещё не проверен. */
data class CardHealth(val serverId: Long, val ok: Boolean? = null, val text: String = "", val checkedAt: Long = 0)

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
    /** IP телефона без туннеля: SiteScope в этот VPN не входит. */
    val directIp: String = ""
)

/** VPN, в котором каждое приложение идёт через свой сервер. Один туннель Android, несколько выходов Xray. */
class AppRouteService : VpnService() {
    private val worker = Executors.newSingleThreadExecutor()
    private val coreLock = Any()
    @Volatile private var tun: ParcelFileDescriptor? = null
    /** Приложения, с которыми поднят текущий интерфейс. */
    private var tunApps: Set<String> = emptySet()
    private var core: CoreController? = null
    private var poller: Thread? = null
    private var monitor: Thread? = null
    private val wake = Semaphore(0)
    /** Номер запуска ядра: проверки прошлого запуска не должны менять новый. */
    @Volatile private var generation = 0

    private var cards: List<AppRoute> = emptyList()
    private val current = HashMap<String, Long>()
    private val failed = ConcurrentHashMap<Long, Long>()
    private val watch = FailureWatch()
    private val limiter = SwitchLimiter()

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                foreground("Запуск маршрутов по приложениям")
                running = true
                _state.update { if (tun == null) AppRoutesState(AppRoutesPhase.STARTING) else it.copy(phase = AppRoutesPhase.STARTING) }
                worker.execute { guarded { apply() } }
            }
            ACTION_CHECK -> { if (monitor != null) wake.release() else if (tun == null) stopSelf() }
            else -> worker.execute { finish("") }
        }
        return START_NOT_STICKY
    }

    private fun guarded(action: () -> Unit) {
        try { action() } catch (e: Throwable) {
            val reason = e.message ?: e.javaClass.simpleName
            note("Ошибка: $reason")
            stopCore()
            if (tun != null && AppRoutes.protect(UceEngine.get(this).db)) block(reason)
            else {
                closeTunnel(); running = false
                _state.value = AppRoutesState(AppRoutesPhase.ERROR, reason)
                stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
            }
        }
    }

    /** Туннель остаётся поднятым без ядра: пакеты приложений карточек никуда не уходят. */
    private fun block(reason: String) {
        running = true
        _state.update { it.copy(phase = AppRoutesPhase.BLOCKED,
            message = "$reason. Приложения туннеля без сети, напрямую они не выходят. Исправьте карточки и нажмите «Применить» или «Выключить»") }
        foreground("Сеть приложений из карточек закрыта")
    }

    /** Первый запуск и «Применить»: прежний интерфейс держится до тех пор, пока не заработает новый. */
    private fun apply() {
        stopCore()
        check(Build.VERSION.SDK_INT >= 29) { "Маршруты по приложениям работают с Android 10" }
        val engine = UceEngine.get(this)
        val applied = AppRoutes.load(engine.db)
        cards = applied.filter { it.enabled && it.serverId > 0 }
        check(cards.isNotEmpty()) { "Нет ни одной включённой карточки с сервером" }
        current.clear(); failed.clear(); watch.clear(); limiter.reset()
        cards.forEach { current[it.pkg] = it.serverId }
        synchronized(events) { events.clear() }
        _state.update { AppRoutesState(AppRoutesPhase.STARTING, applied = AppRoutes.encode(applied), directIp = it.directIp) }

        if (tun == null) {
            // Чужой или другой собственный VPN не заменяется молча: пользователь выключает его сам.
            val deadline = System.currentTimeMillis() + 4000
            while (VpnNetworkCoordinator.snapshot(this).vpnPresent && System.currentTimeMillis() < deadline) Thread.sleep(200)
            check(!VpnNetworkCoordinator.snapshot(this).vpnPresent) { "Сначала выключите другой VPN (в том числе VPN SiteScope и защиту от утечки)" }
        }
        val wanted = cards.map { it.pkg }.toSet()
        if (tun == null || tunApps != wanted) establish(wanted)
        startCore()
    }

    /** Android заменяет собственный активный интерфейс новым без промежутка без VPN. */
    private fun establish(apps: Set<String>) {
        val builder = Builder().setSession("SiteScope · приложения").setMtu(AppRouteConfig.MTU)
            .addAddress("10.10.16.1", 30).addRoute("0.0.0.0", 0).addDnsServer(AppRouteConfig.VPN_DNS)
            .addAddress("fc00::10:10:16:1", 126).addRoute("::", 0)
        // В туннель входят только приложения из карточек; SiteScope и остальные идут напрямую.
        apps.forEach { pkg ->
            try { builder.addAllowedApplication(pkg) }
            catch (e: PackageManager.NameNotFoundException) { error("Приложение «${cards.firstOrNull { it.pkg == pkg }?.label ?: pkg}» не установлено") }
        }
        val descriptor = builder.establish() ?: error("Android не создал VPN. Разрешите VPN и повторите")
        val old = tun
        tun = descriptor
        tunApps = apps
        runCatching { old?.close() }
    }

    /** Строит выходы по текущему выбору карточек и запускает ядро на уже поднятом интерфейсе. */
    private fun startCore() {
        val descriptor = tun ?: error("Интерфейс VPN закрыт")
        val engine = UceEngine.get(this)
        val uidPackage = HashMap<Int, MutableList<String>>()
        val uidOf = cards.associate { card ->
            val uid = try { packageManager.getPackageUid(card.pkg, 0) }
                catch (e: PackageManager.NameNotFoundException) { error("Приложение «${card.label}» не установлено") }
            uidPackage.getOrPut(uid) { mutableListOf() } += card.pkg
            card.pkg to uid
        }
        // Приложения с общим системным идентификатором идут через один сервер.
        uidPackage.values.forEach { packages -> val first = current.getValue(packages.first()); packages.forEach { current[it] = first } }

        val groups = cards.groupBy { current.getValue(it.pkg) }.entries.toList()
        val problems = HashMap<Long, String>()
        val exits = groups.mapIndexed { index, (serverId, members) ->
            val tag = "app-exit-$index"
            val uids = members.map { uidOf.getValue(it.pkg) }.distinct()
            try {
                val server = engine.server(serverId) ?: error("Сервер удалён из базы")
                check(!server.blocked) { "Сервер в чёрном списке" }
                // Адрес из публичного списка не должен вести внутрь устройства или локальной сети.
                val address = AddressGuard.resolve(server.host, server.userProvided)
                AppExit(tag, AppRouteConfig.outbound(server, if (server.engine == Engine.NATIVE) address else null), uids, server.latencyMs.toLong())
            } catch (e: Exception) {
                problems[serverId] = e.message ?: e.javaClass.simpleName
                AppExit.blocked(tag, uids)
            }
        }
        val number = ++generation
        val exitCards = groups.map { group -> group.value.map { it.pkg } }
        _state.update { s -> s.copy(health = cards.associate { card ->
            val id = current.getValue(card.pkg)
            card.pkg to CardHealth(id, if (id in problems) false else null, problems[id] ?: "Проверяю сервер в туннеле…")
        }) }
        if (exits.all { it.dead }) {
            // Ядро не запускается, но проверка продолжает искать замену.
            if (!AppRoutes.protect(engine.db)) error(problems.values.firstOrNull() ?: "Нет пригодного сервера")
            block(problems.values.firstOrNull() ?: "Нет пригодного сервера")
            startMonitor(number, emptyList(), exits, exitCards)
            return
        }
        val probes = exits.map { AppProbe(freePort(), "probe", UUID.randomUUID().toString()) }
        val config = AppRouteConfig.build(exits, probes, "warning")
        note("Запуск: " + exits.indices.joinToString { i -> exitCards[i].joinToString("+") + " → " + exits[i].outbound.optString("protocol") })

        XrayAssets.prepare(this)
        val controller = Libv2ray.newCoreController(object : CoreCallbackHandler {
            override fun onEmitStatus(code: Long, status: String?): Long = 0
            override fun startup(): Long = 0
            override fun shutdown(): Long = 0
        })
        synchronized(coreLock) { core = controller }
        controller.registerProcessFinder(finder(uidPackage))
        controller.startLoop(config, descriptor.fd)
        check(controller.isRunning) { "Xray не принял конфигурацию маршрутов" }
        running = true
        _state.update { it.copy(phase = AppRoutesPhase.ON, message = "Приложений: ${cards.size}, серверов: ${exits.count { e -> !e.dead }}") }
        foreground("Приложений: ${cards.size} · серверов: ${exits.size}")
        startStats(number, controller, exits.indices.associate { exits[it].tag to exitCards[it] })
        startMonitor(number, probes, exits, exitCards)
    }

    private fun finder(uidPackage: Map<Int, List<String>>): libv2ray.ProcessFinder {
        val connectivity = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val seen = object : LinkedHashMap<String, Int>(64, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Int>) = size > 2048
        }
        return object : libv2ray.ProcessFinder {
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
        }
    }

    private fun startStats(number: Int, controller: CoreController, exitPackages: Map<String, List<String>>) {
        poller = Thread({
            try {
                while (number == generation) {
                    Thread.sleep(2000)
                    exitPackages.forEach { (tag, packages) ->
                        // Счётчики Xray отдаются приращениями. Если сервер общий, объём общий для его приложений.
                        val used = synchronized(coreLock) {
                            if (number != generation || core !== controller) null
                            else controller.queryStats(tag, "uplink") to controller.queryStats(tag, "downlink")
                        } ?: return@forEach
                        val (up, down) = used
                        if (up > 0 || down > 0) _state.update { s -> s.copy(traffic = s.traffic + packages.associateWith { p ->
                            val old = s.traffic[p] ?: AppTraffic()
                            old.copy(up = old.up + up, down = old.down + down)
                        }) }
                    }
                }
            } catch (_: InterruptedException) { }
        }, "SiteScopeAppRouteStats").also { it.start() }
    }

    private data class ExitCheck(val ok: Boolean, val text: String)

    private fun exitIp(via: Upstream?): Pair<Pair<String, String>?, String> {
        var reason = "нет ответа"
        for (target in TargetManager.BUILT_IN.filter { it.category == TargetCategory.EXIT_IP }) {
            if (Thread.currentThread().isInterrupted) break
            try {
                val response = ProxyClient.fetch(via, target.url, 8000)
                val parsed = if (response.code == 200) TargetManager.parseExit(response.body) else null
                if (parsed != null) return parsed to ""
                reason = "ответ ${response.code}"
            } catch (e: Exception) { reason = e.message ?: e.javaClass.simpleName }
        }
        return null to reason
    }

    /** Выход проверяется через работающее ядро: тем же сервером, которым идёт приложение. */
    private fun checkExit(index: Int, probe: AppProbe): ExitCheck {
        val via = Upstream(Protocol.SOCKS5, "127.0.0.1", probe.port, probe.user, probe.password)
        val started = System.nanoTime()
        val (found, reason) = exitIp(via)
        val took = (System.nanoTime() - started) / 1_000_000
        // Достаточно любого HTTP-ответа: проверяется, пропускает ли сервер соединение с DNS.
        val dns = try { ProxyClient.fetch(via, AppRouteConfig.dnsUrl(index), 8000); "" }
            catch (e: Exception) { "DNS через сервер недоступен: ${e.message ?: e.javaClass.simpleName}" }
        // Сервис «мой IP» может быть недоступен через рабочий прокси: ответ DNS тоже подтверждает связь.
        val ok = found != null || dns.isEmpty()
        val text = (if (found != null) "Отвечает за $took мс · выход ${found.first} ${found.second}".trim()
            else if (ok) "Отвечает, выходной IP не определён: $reason" else "Не отвечает: $reason") +
            (if (dns.isEmpty()) "" else " · $dns")
        return ExitCheck(ok, text)
    }

    /** Периодический контроль каждого выхода и замена отказавшего сервера. */
    private fun startMonitor(number: Int, probes: List<AppProbe>, exits: List<AppExit>, exitCards: List<List<String>>) {
        wake.drainPermits()
        val snapshot = cards.toList()
        monitor = Thread({
            try {
                if (probes.isNotEmpty()) {
                    val direct = exitIp(null).first?.first.orEmpty()
                    if (number == generation && direct.isNotEmpty()) _state.update { it.copy(directIp = direct) }
                }
                while (number == generation) {
                    val down = mutableListOf<Long>()
                    exits.forEachIndexed { i, exit ->
                        if (number != generation) return@Thread
                        val id = _state.value.health[exitCards[i].first()]?.serverId ?: return@forEachIndexed
                        if (exit.dead) { down += id; return@forEachIndexed }
                        val result = checkExit(i, probes[i])
                        if (number != generation) return@Thread
                        val before = _state.value.health[exitCards[i].first()]?.ok
                        _state.update { s -> s.copy(health = s.health + exitCards[i].associateWith { CardHealth(id, result.ok, result.text, System.currentTimeMillis()) }) }
                        if (before != result.ok) note("${exitCards[i].joinToString("+")}: ${result.text}")
                        if (watch.report(id, result.ok)) down += id
                    }
                    if (down.isNotEmpty() && number == generation && failover(number, down, snapshot)) return@Thread
                    wake.tryAcquire(if (watch.suspicious()) 10L else 45L, TimeUnit.SECONDS)
                    wake.drainPermits()
                }
            } catch (_: InterruptedException) {
            } catch (e: Exception) { note("Контроль остановлен: ${e.message ?: e.javaClass.simpleName}") }
        }, "SiteScopeAppRouteMonitor").also { it.start() }
    }

    /** Подбирает замену отказавшим серверам. true — запрошен перезапуск ядра с новым выбором. */
    private fun failover(number: Int, down: List<Long>, snapshot: List<AppRoute>): Boolean {
        val engine = UceEngine.get(this)
        // Без основной сети серверы не виноваты и не заменяются.
        if (!engine.online() || exitIp(null).first == null) { note("Нет основной сети: серверы не меняются"); watch.clear(); return false }
        if (limiter.waitMs() > 0) return false
        val now = System.currentTimeMillis()
        val choice = HashMap<String, Long>()
        val checked = HashMap<Long, Boolean>()
        val pool = engine.db.candidates()
        for (card in snapshot) {
            val active = _state.value.health[card.pkg]?.serverId ?: continue
            if (active !in down) continue
            failed[active] = now + AppReserve.RETRY_MS
            val excluded = failed.filterValues { it > now }.keys
            val next = AppReserve.candidates(card, engine.server(card.serverId), pool, excluded).firstOrNull { id ->
                if (number != generation) return false
                checked.getOrPut(id) { usable(engine, id) }
            }
            if (next != null) choice[card.pkg] = next
        }
        if (number != generation) return false
        if (choice.isEmpty()) { note("Замены нет: приложения остаются в туннеле и напрямую не выходят"); return false }
        limiter.attempt()
        worker.execute {
            if (number != generation) return@execute
            guarded {
                choice.forEach { (pkg, id) -> note("$pkg: замена сервера ${current[pkg]} → $id"); current[pkg] = id }
                down.forEach { watch.forget(it) }
                stopCore()
                startCore()
            }
        }
        return true
    }

    /** Классический прокси проверяется напрямую до переключения; профиль Xray проверит уже туннель. */
    private fun usable(engine: UceEngine, id: Long): Boolean {
        val server = engine.server(id) ?: return false
        if (server.blocked || !AppRoutes.supported(server.protocol)) return false
        val result = runCatching { runBlocking { engine.checkClassic(server) } }.getOrElse { return false } ?: return true
        engine.db.record(server.id, result); engine.changed()
        return result.outcome == Outcome.SUCCESS
    }

    private fun freePort() = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }

    private fun count(packages: List<String>?) = _state.update { s ->
        if (packages == null) s.copy(unknown = s.unknown + 1)
        else s.copy(traffic = s.traffic + packages.associateWith { p ->
            val old = s.traffic[p] ?: AppTraffic()
            old.copy(connections = old.connections + 1)
        })
    }

    /** Останавливает ядро и проверки. Интерфейс VPN остаётся открытым. */
    private fun stopCore() {
        generation++
        val thread = monitor
        monitor = null
        thread?.interrupt()
        poller?.interrupt(); poller?.join(1000); poller = null
        synchronized(coreLock) {
            core?.let { c -> runCatching { if (c.isRunning) c.stopLoop() }; runCatching { c.registerProcessFinder(null) } }
            core = null
        }
    }

    private fun closeTunnel() {
        runCatching { tun?.close() }
        tun = null
        tunApps = emptySet()
    }

    private fun finish(message: String) {
        stopCore(); closeTunnel(); running = false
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
            stopCore(); closeTunnel(); running = false
            if (_state.value.phase != AppRoutesPhase.ERROR) _state.value = AppRoutesState()
        }
        worker.shutdown()
        super.onDestroy()
    }

    companion object {
        const val ACTION_START = "pro.sitescope.app.approutes.START"
        const val ACTION_STOP = "pro.sitescope.app.approutes.STOP"
        const val ACTION_CHECK = "pro.sitescope.app.approutes.CHECK"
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

        /** Внеочередная проверка всех выходов. */
        fun checkNow(context: Context) { if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(ACTION_CHECK)) }

        /** Вызывается и другими VPN-режимами SiteScope: системный VPN у Android один. */
        @JvmStatic fun stop(context: Context) {
            if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(ACTION_STOP))
        }
    }
}
