package ms.contour.scope.uce
import ms.contour.scope.network.AddressGuard
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.CoroutineScope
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
import android.os.SystemClock
import android.os.ParcelFileDescriptor
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.runBlocking
import libv2ray.CoreCallbackHandler
import libv2ray.CoreController
import libv2ray.Libv2ray
import org.json.JSONObject
import ms.contour.scope.VpnNetworkCoordinator
import ms.contour.scope.XrayAssets
import ms.contour.scope.vpn.CaptureHub
import ms.contour.scope.vpn.Mitm
import ms.contour.scope.vpn.TlsInspectorHub
import ms.contour.scope.vpn.TunTee
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit
/** VPN, в котором каждое приложение идёт через свой сервер. Один туннель Android, несколько выходов Xray. */
class AppRouteService : VpnService() {
    private val worker = java.util.concurrent.ScheduledThreadPoolExecutor(1).apply {
        setExecuteExistingDelayedTasksAfterShutdownPolicy(false)
        removeOnCancelPolicy = true
    }
    @Volatile private var startSequence = 0L
    @Volatile private var destroyed = false
    private val coreLock = Any()
    @Volatile private var tun: ParcelFileDescriptor? = null
    /** Приложения, с которыми поднят текущий интерфейс. */
    private var tunApps: Set<String> = emptySet()
    private var core: CoreController? = null
    /** Отпечаток DNS и «своих адресов», с которыми запущено ядро: только они требуют его перезапуска. */
    private var coreSettings = ""
    private var appliedOptions = AppRouteOptions(emptyMap(), emptyList())
    private val liveExits = LinkedHashSet<String>()
    private val liveEntries = LinkedHashSet<String>()
    /** Приложение → метка выхода, которым оно идёт сейчас. */
    private var liveApps: Map<Int, String> = emptyMap()
    @Volatile private var uidPackages: Map<Int, List<String>> = emptyMap()
    /** Карточки, в счётчики которых идут соединения приложения. */
    @Volatile private var uidCards: Map<Int, List<String>> = emptyMap()
    /** Адреса серверов живут вместе с туннелем: новый ответ DNS не должен пересоздавать неизменный выход. */
    private val addresses = HashMap<Long, InetAddress?>()
    private val probeOf = HashMap<String, AppProbe>()
    private val relays = AppRelays(this); private val quicProof = RemoteQuicEvidence()
    private val mitmPorts = HashMap<String, Pair<Int, Int>>()
    private var recordSet: Pair<Set<Int>, Set<Int>>? = null
    private var poller: Thread? = null
    private var monitor: Thread? = null
    private val wake = Semaphore(0)
    /** Номер запуска ядра: проверки прошлого запуска не должны менять новый. */
    @Volatile private var generation = 0
    private var cards: List<AppRoute> = emptyList()
    private val current = HashMap<String, Long>()
    /** Когда карточка перешла на нынешний сервер: отсчёт смены по расписанию. */
    private val since = ConcurrentHashMap<String, Long>()
    private val failed = ConcurrentHashMap<Long, Long>()
    private val watch = FailureWatch()
    private val limiter = SwitchLimiter()
    /** Перехватчик пакетов между интерфейсом и ядром. */
    private var tee: TunTee? = null
    @Volatile private var recordFilter: AppPacketFilter? = null
    /** Запись начата этим туннелем; чужую запись он не трогает. */
    @Volatile private var ownCapture = false
    @Volatile private var inspector = false

    private var sessionTicket = 0L
    private val sessionState = SessionState()
    private inner class SessionState {
        var value: AppRoutesState
            get() = _state.value
            set(next) {
                if (sessionTicket <= 0 || reportTicket != sessionTicket) return
                if (next.phase in listOf(AppRoutesPhase.ON, AppRoutesPhase.STARTING, AppRoutesPhase.BLOCKED) && !ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, sessionTicket)) return
                _state.value = next
                ms.contour.scope.vpn.session.VpnSessionManager.report(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, slotPhase(next.phase), next.message, sessionTicket)
            }
        fun update(transform: (AppRoutesState) -> AppRoutesState) { value = transform(value) }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null) {
            // Android may recreate the foreground service after reclaiming its process.
            // A fresh ticket is acquired through the same single-slot manager.
            val manager = ms.contour.scope.vpn.session.VpnSessionManager
            val restored = AppRouteAutostart.shouldResume(AppRouteAutostart.wanted(this), manager.consentIntent(this) == null) &&
                !manager.slot.phase.occupies && runCatching {
                    manager.startAppRoutes(this, ms.contour.scope.vpn.session.VpnOrigin.AUTOMATIC)
                }.getOrDefault(false)
            if (!restored) stopSelf(startId)
            return if (restored) START_STICKY else START_NOT_STICKY
        }
        val ticket = ms.contour.scope.vpn.session.VpnSessionManager.ticket(intent)
        if (intent.action == ACTION_START) {
            if (!ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, ticket)) { if (tun == null) stopSelf(startId); return START_NOT_STICKY }
            sessionTicket = ticket
            reportTicket = ticket
        } else if (ticket != sessionTicket || ticket == 0L) return START_NOT_STICKY
        when (intent.action) {
            ACTION_START -> {
                foreground("Запуск маршрутов по приложениям")
                running = true
                val sequence = ++startSequence
                val automatic = intent.getBooleanExtra(ms.contour.scope.vpn.session.VpnContract.AUTOMATIC_RESTORE, false)
                // Применение на ходу не должно выглядеть как перезапуск.
                sessionState.update { when { tun == null -> AppRoutesState(AppRoutesPhase.STARTING); it.phase == AppRoutesPhase.ON -> it
                    else -> it.copy(phase = AppRoutesPhase.STARTING) } }
                worker.execute { if (automatic) restore(sequence, 0) else guarded { apply() } }
            }
            ACTION_RETURN -> {
                val pkg = intent?.getStringExtra(EXTRA_PKG).orEmpty()
                if (!active) stopSelf() else worker.execute { returnPrimary(pkg) }
            }
            ACTION_CHECK -> { if (monitor != null) wake.release() else if (tun == null && !AppRouteAutostart.wanted(this)) stopSelf() }
            ACTION_RECORD_START, ACTION_RECORD_STOP, ACTION_INSPECTOR_START, ACTION_INSPECTOR_STOP -> {
                val action = intent?.action
                if (!active) stopSelf() else worker.execute {
                    if (tun != null) when (action) {
                        ACTION_RECORD_START -> startRecording()
                        ACTION_RECORD_STOP -> stopRecording()
                        else -> switchInspector(action == ACTION_INSPECTOR_START)
                    }
                }
            }
            else -> {
                AppRouteAutostart.set(this, false)
                ++startSequence
                worker.execute { finish("") }
                return START_NOT_STICKY
            }
        }
        return if (AppRouteAutostart.wanted(this)) START_STICKY else START_NOT_STICKY
    }

    private fun restoreCurrent(sequence: Long): Boolean =
        !destroyed && sequence == startSequence &&
            AppRouteAutostart.wanted(this) &&
            ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, sessionTicket)

    private fun restore(sequence: Long, failures: Int) {
        if (!restoreCurrent(sequence)) return
        val manager = ms.contour.scope.vpn.session.VpnSessionManager
        if (manager.consentIntent(this) != null) {
            AppRouteAutostart.set(this, false)
            finish("Разрешение VPN отозвано")
            return
        }
        guarded(sequence, failures) {
            if (tun == null) {
                val network = VpnNetworkCoordinator.snapshot(this)
                if (network.underlying == null || network.vpnPresent) {
                    val reason = if (network.vpnPresent) "Ожидание освобождения VPN" else "Ожидание Wi-Fi или мобильной сети"
                    waitRestore(sequence, failures, reason, false)
                    return@guarded
                }
                VpnNetworkCoordinator.awaitReady(this, 15000L, {
                    if (!restoreCurrent(sequence)) throw InterruptedException("Запуск отменён")
                }, null)
            }
            if (restoreCurrent(sequence)) apply()
        }
    }

    private fun waitRestore(sequence: Long, failures: Int, reason: String, networkReady: Boolean): Boolean {
        val delay = AppRouteAutostart.retryDelaySeconds(AppRouteAutostart.wanted(this),
            ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(this) == null,
            restoreCurrent(sequence), networkReady, failures) ?: return false
        if (tun == null) sessionState.update { it.copy(phase = AppRoutesPhase.STARTING, message = reason) }
        foreground("$reason · повтор через $delay с")
        worker.schedule({ restore(sequence, if (networkReady) failures + 1 else failures) }, delay, TimeUnit.SECONDS)
        return true
    }

    private fun guarded(restoreSequence: Long? = null, failures: Int = 0, action: () -> Unit) {
        try { action() } catch (e: Throwable) {
            val reason = e.message ?: e.javaClass.simpleName
            note("Ошибка: $reason")
            if (restoreSequence != null && !restoreCurrent(restoreSequence)) return
            stopCore()
            val protected = tun != null && AppRoutes.protect(UceEngine.get(this).db)
            if (protected) block(reason) else closeTunnel()
            if (restoreSequence != null && waitRestore(restoreSequence, failures, reason,
                    VpnNetworkCoordinator.snapshot(this).underlying != null)) return
            if (!protected) {
                running = false
                // Failure is not a user Stop. Leave the persistent request intact.
                sessionState.value = AppRoutesState(AppRoutesPhase.ERROR, reason)
                stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
            }
        }
    }

    /** Туннель остаётся поднятым без ядра: пакеты приложений карточек никуда не уходят. */
    private fun block(reason: String) {
        dropTee()
        relays.clear()
        running = true
        sessionState.update { it.copy(phase = AppRoutesPhase.BLOCKED,
            message = "$reason. Приложения туннеля без сети, напрямую они не выходят. Исправьте карточки и нажмите «Применить» или «Выключить»", tapped = false) }
        foreground("Сеть приложений из карточек закрыта")
    }

    /**
     * Первый запуск и «Применить». Работающее ядро не перезапускается: меняется только то, что относится
     * к изменённым карточкам, поэтому соединения остальных приложений сохраняются.
     */
    private fun apply() {
        check(ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, sessionTicket)) { "VPN-сеанс отменён" }
        check(AppRouteAutostart.wanted(this)) { "VPN-сеанс отменён" }
        check(Build.VERSION.SDK_INT >= 29) { "Маршруты по приложениям работают с Android 10" }
        val engine = UceEngine.get(this)
        val applied = AppRoutes.load(engine.db)
        val nextCards = applied.filter { it.enabled && it.assigned }
        val conflict = AppSmartDns.conflict(nextCards)
        val smart = if (conflict == null) AppSmartDns.activePolicies(nextCards) else emptyList()
        val resolved = runCatching { AppSmartDnsRuntime.resolve(this, smart) }
        val failure = conflict ?: resolved.exceptionOrNull()?.let { it.message ?: "Не удалось подготовить Smart DNS" }
        if (failure != null) {
            note(failure)
            if (tun == null || core == null) error(failure)
            sessionState.update { it.copy(message = failure) }
            return
        }
        pauseWatch()
        val previous = if (core == null) emptyList() else cards
        val running = HashMap(current)
        val started = HashMap(since)
        cards = nextCards
        check(cards.isNotEmpty()) { "Нет ни одной включённой карточки с сервером" }
        failed.clear(); watch.clear(); limiter.reset()
        val fresh = core == null || tun == null
        if (fresh) { current.clear(); since.clear(); addresses.clear() }
        current.clear(); since.clear()
        cards.forEach { card ->
            // Новая карточка, выделенная из прежней, наследует её сервер.
            val old = previous.firstOrNull { it.id == card.id } ?: previous.firstOrNull { card.pkg in it.packages }
            // Карточка с прежним набором серверов остаётся на том, которым идёт сейчас, даже если это запасной.
            val keep = old != null && old.chain() == card.chain() && old.id in running
            current[card.id] = if (keep) running.getValue(old!!.id) else card.effectiveServerId
            since[card.id] = (if (keep) started[old!!.id] else null) ?: SystemClock.elapsedRealtime()
        }
        if (fresh) {
            synchronized(events) { events.clear() }
            sessionState.update { AppRoutesState(AppRoutesPhase.STARTING, applied = AppRoutes.encode(applied), directIp = it.directIp, recording = it.recording) }
        } else {
            val kept = cards.map { it.id }.toSet()
            sessionState.update { s -> s.copy(applied = AppRoutes.encode(applied), traffic = s.traffic.filterKeys { it in kept },
                health = s.health.filterKeys { id -> id in kept && previous.firstOrNull { it.id == id }?.smartDns == cards.first { it.id == id }.smartDns }) }
        }

        if (tun == null) {
            // Чужой или другой собственный VPN не заменяется молча: пользователь выключает его сам.
            val deadline = System.currentTimeMillis() + 4000
            while (VpnNetworkCoordinator.snapshot(this).vpnPresent && System.currentTimeMillis() < deadline) Thread.sleep(200)
            check(!VpnNetworkCoordinator.snapshot(this).vpnPresent) { "Сначала выключите другой VPN (в том числе VPN «Контур» и защиту от утечки)" }
        }
        val wanted = cards.flatMap { it.packages }.filter { installed(it) }.toSet()
        // Без списка приложений Android завёл бы в туннель весь телефон.
        check(wanted.isNotEmpty()) { "Приложения из карточек не установлены" }
        check(AppRouteAutostart.wanted(this)) { "VPN-сеанс отменён" }
        if (tun == null || tunApps != wanted) establish(wanted)
        if (cards.none { it.record }) stopRecording()
        if (fresh) AppDpiStartup.awaitIfNeeded(this, engine, cards)?.let(::note)
        appliedOptions = AppRouteEnv.load(this, engine.db).copy(smartDns = resolved.getOrThrow())
        sync()
    }

    private fun installed(pkg: String) = try { packageManager.getPackageUid(pkg, 0); true }
        catch (e: PackageManager.NameNotFoundException) { note("$pkg не установлено: пропущено"); false }

    private fun returnPrimary(id: String) {
        if (core == null) return
        val card = cards.firstOrNull { it.id == id } ?: return
        pauseWatch()
        guarded {
            note("${card.title}: возврат на основной сервер")
            current[id] = card.effectiveServerId
            since[id] = SystemClock.elapsedRealtime()
            failed.remove(card.serverId); watch.forget(card.serverId); addresses.remove(card.serverId)
            sync()
        }
    }

    /** Перехватчик стоит между интерфейсом и ядром всегда: он позволяет заменить интерфейс и включить запись на ходу. */
    private fun newTee(): ParcelFileDescriptor {
        val descriptor = tun ?: error("Интерфейс VPN закрыт")
        dropTee()
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        AppDomains.attach(this); TlsInspectorHub.listener = { h -> AppDomains.onHello(h, uidCards[owner(cm, h.transport.startsWith("UDP"), h.source, h.sourcePort, h.remote, h.remotePort)]) }
        val next = TunTee(descriptor, this) { packet, length ->
            if (ownCapture) recordFilter?.offer(packet, length, System.currentTimeMillis()) { data, size, time -> CaptureHub.record(data, size, time) }
            TlsInspectorHub.observe(packet, length)
        }
        next.start()
        tee = next
        return next.tunnelSide
    }

    private fun dropTee() { tee?.stop(); tee = null; TlsInspectorHub.listener = null }

    private fun startRecording() {
        if (ownCapture) return
        if (tee == null || cards.none { it.record }) { note("Запись: включите «Записывать» хотя бы у одной карточки и примените"); return }
        if (CaptureHub.active()) { note("Запись уже идёт в другом режиме"); return }
        try {
            recordFilter?.forget()
            CaptureHub.start(File(filesDir, "captures"), "")
            ownCapture = true
            sessionState.update { it.copy(recording = AppRecording(active = true)) }
            note("Запись начата")
        } catch (e: Exception) { note("Не удалось начать запись: ${e.message ?: e.javaClass.simpleName}") }
    }

    private fun stopRecording() {
        if (!ownCapture) return
        ownCapture = false
        CaptureHub.stop()
        sessionState.update { it.copy(recording = AppRecording()) }
        note("Запись остановлена")
    }

    private fun switchInspector(on: Boolean) { if (inspector != on) { inspector = on; TlsInspectorHub.setEnabled(on) } }

    /** Android заменяет собственный активный интерфейс новым без промежутка без VPN. */
    private fun establish(apps: Set<String>) {
        val builder = Builder().setSession("«Контур» · приложения").setMtu(AppRouteConfig.MTU)
            .addAddress("10.10.16.1", 30).addRoute("0.0.0.0", 0).addDnsServer(AppRouteConfig.VPN_DNS)
            .addAddress("fc00::10:10:16:1", 126).addRoute("::", 0)
        // В туннель входят только приложения из карточек; «Контур» и остальные идут напрямую.
        apps.forEach { pkg ->
            try { builder.addAllowedApplication(pkg) }
            catch (e: PackageManager.NameNotFoundException) { error("Приложение $pkg удалено. Нажмите «Применить» ещё раз") }
        }
        val descriptor = builder.establish() ?: error("Android не создал VPN. Разрешите VPN и повторите")
        val old = tun
        tun = descriptor
        tunApps = apps
        // Ядро продолжает читать свою сторону перехватчика, меняется только интерфейс под ним.
        tee?.swap(descriptor)
        runCatching { old?.close() }
    }

    /** Строит выходы по текущему выбору карточек и приводит к ним ядро, запуская его только при необходимости. */
    private fun sync() {
        val engine = UceEngine.get(this)
        // Системный идентификатор достаётся первой карточке, где он встретился: у общего UID путь один.
        val packagesByUid = HashMap<Int, MutableList<String>>()
        val ownerOf = LinkedHashMap<Int, AppRoute>()
        cards.forEach { card ->
            card.packages.forEach { pkg ->
                val uid = try { packageManager.getPackageUid(pkg, 0) } catch (e: PackageManager.NameNotFoundException) { return@forEach }
                packagesByUid.getOrPut(uid) { mutableListOf() } += pkg
                ownerOf.putIfAbsent(uid, card)
            }
        }
        check(ownerOf.isNotEmpty()) { "Приложения из карточек не установлены" }
        val uidsOf = cards.associate { card -> card.id to ownerOf.filter { it.value.id == card.id }.keys.toList() }
        // Карточка, все приложения которой делят UID с карточкой выше, идёт вместе с ней.
        val follows = cards.filter { uidsOf.getValue(it.id).isEmpty() }.mapNotNull { card ->
            ownerOf.entries.firstOrNull { entry -> card.packages.any { it in packagesByUid[entry.key].orEmpty() } }?.let { card.id to it.value.id }
        }.toMap()
        follows.forEach { (card, owner) -> current[card] = current.getValue(owner) }; AppPreflight.heal(engine, cards, current, failed) { usable(engine, it) }.forEach(::note)

        val groups = cards.filter { uidsOf.getValue(it.id).isNotEmpty() }.groupBy { card ->
            val server = current.getValue(card.id)
            val sites = if (card.smartDns == null && card.siteRuleActive && card.siteServer != server) SiteKey(card.sites, card.siteServer, card.blocked) else SiteKey(emptyList(), 0L, card.blocked, card.smartDns != null, card.smartDns?.copy(automaticDomains = null))
            Triple(server, card.decrypt, sites)
        }.entries.toList()
        val problems = HashMap<Long, String>()
        val relayedNow = HashSet<Long>()
        fun exitFor(serverId: Long, uids: List<Int>, decrypt: Boolean, smart: Boolean = false): AppExit {
            val tag = "$serverId"
            if (serverId == AppRoutes.DIRECT) {
                val outbound = AppExit.directOutbound()
                if (smart) outbound.getJSONObject("settings").put("domainStrategy", "ForceIPv4")
                return AppExit(tag, outbound, uids, 0, smartDns = smart, serverId = serverId)
            }
            return try {
                val server = engine.server(serverId) ?: error("Сервер удалён из базы")
                check(!server.blocked) { "Сервер в чёрном списке" }
                // Адрес из публичного списка не должен вести внутрь устройства или локальной сети.
                val address = if (serverId in addresses) addresses[serverId]
                    else AddressGuard.resolve(server.host, server.userProvided).also { addresses[serverId] = it }
                check(!decrypt || AppRoutes.worksWithDecrypt(server.protocol)) {
                    "SOCKS4 не подходит для расшифровки: имена сайтов узнал бы обычный DNS телефона. Выключите расшифровку или выберите другой сервер"
                }
                val relay = relays.forServer(server, address)?.also { relayedNow += serverId }
                AppExit(tag, AppRouteConfig.outbound(server, address, relay), uids, server.latencyMs.toLong(), serverId = serverId)
            } catch (e: Exception) {
                problems[serverId] = e.message ?: e.javaClass.simpleName
                AppExit.blocked(tag, uids)
            }
        }
        // Отдельный выход на каждый сервер сайтов-исключений. Неисправный закрывает эти сайты, а не выпускает их мимо.
        val siteIds = groups.map { it.key.third.second }.filter { it != 0L }.distinct()
        val siteExits = siteIds.map { id ->
            val decrypted = groups.any { it.key.second && it.key.third.second == id }
            AppRouteConfig.named(exitFor(id, emptyList(), decrypted), "site")
        }
        val exits = groups.map { (key, members) ->
            val (serverId, decrypt, sites) = key
            val rawExit = exitFor(serverId, members.flatMap { uidsOf.getValue(it.id) }, decrypt, sites.smartDns)
            val scoped = sites.smartDnsPolicy?.let { rawExit.copy(tag = "${rawExit.tag}-${AppRouteConfig.digest(it.providerId + "|" + it.domains.joinToString(","))}") }
                ?: rawExit
            AppRouteConfig.named(scoped.copy(
                decrypt = decrypt, sites = sites.first, blocked = sites.blocked,
                sitesVia = if (sites.second == 0L) "" else siteExits[siteIds.indexOf(sites.second)].tag), "exit")
        }.let { quicProof.apply(this, core.takeIf { coreSettings == AppRouteEnv.runtimeSignature(appliedOptions) }, it) }
        val number = ++generation
        fun withFollowers(ids: List<String>) = ids + follows.filter { it.value in ids }.keys
        val exitCards = groups.map { group -> withFollowers(group.value.map { it.id }) }
        val siteCards = siteIds.map { id -> withFollowers(groups.filter { it.key.third.second == id }.flatMap { g -> g.value.map { it.id } }) }
        fun titles(ids: List<String>) = ids.joinToString("+") { id -> cards.firstOrNull { it.id == id }?.title ?: id }
        sessionState.update { s -> s.copy(siteHealth = siteIds.indices.flatMap { i ->
            val id = siteIds[i]
            val health = CardHealth(id, if (id in problems) false else null, problems[id] ?: if (id == AppRoutes.DIRECT) "напрямую" else "проверяю…")
            siteCards[i].map { card -> card to (s.siteHealth[card]?.takeIf { it.serverId == id && id !in problems } ?: health) }
        }.toMap()) }
        sessionState.update { s -> s.copy(health = cards.associate { card ->
            val id = current.getValue(card.id)
            // Результат проверки неизменного сервера не сбрасывается.
            card.id to (s.health[card.id]?.takeIf { it.serverId == id && id !in problems }
                ?: CardHealth(id, if (id in problems) false else null, problems[id] ?: "Проверяю сервер в туннеле…"))
        }) }
        val dead = exits.all { it.dead }
        if (dead && !AppRoutes.protect(engine.db)) error(problems.values.firstOrNull() ?: "Нет пригодного сервера")
        val checked = exits + siteExits
        val probes = checked.map { exit -> probeOf.getOrPut(exit.tag) { AppProbe(freePort(), "probe", UUID.randomUUID().toString()) } }
        var options = appliedOptions
        val signature = AppRouteEnv.runtimeSignature(options)
        val decrypting = exits.filter { it.decrypt && !it.dead }
        if (decrypting.isNotEmpty()) {
            val certificate = Mitm.ensureCa(this)
            options = options.copy(mitm = MitmSetup(certificate.absolutePath, Mitm.keyFile(this).absolutePath,
                Mitm.keyLogFile(this).absolutePath, decrypting.associate { exit ->
                    exit.tag to mitmPorts.getOrPut(exit.tag) { freePort() to freePort() } }))
        }
        val plan = AppRouteConfig.plan(exits, probes, options, siteExits)
        note("Применяется: " + exits.indices.joinToString { i -> titles(exitCards[i]) + " → " + exits[i].outbound.optString("protocol") +
            (if (exits[i].decrypt) " +расшифровка" else "") + (if (exits[i].sites.isNotEmpty()) " +сайтов ${exits[i].sites.size}" else "") })
        // Пишутся только приложения с включённой записью; у общего UID — все вместе.
        val recorded = cards.filter { it.record }.flatMap { uidsOf.getValue(it.id) }.toSet()
        val tunnelUids = ownerOf.keys.toSet()
        if (recordSet != recorded to tunnelUids) {
            val connectivity = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            recordFilter = AppPacketFilter(recorded, tunnelUids) { udp, localIp, localPort, remoteIp, remotePort ->
                owner(connectivity, udp, localIp, localPort, remoteIp, remotePort)
            }
            recordSet = recorded to tunnelUids
        }
        uidPackages = packagesByUid
        uidCards = ownerOf.mapValues { entry -> withFollowers(listOf(entry.value.id)) }
        val apps = exits.flatMap { exit -> exit.uids.map { it to exit.tag } }.toMap()
        // DNS и «свои адреса» ядро читает только при запуске.
        if (core != null && signature != coreSettings) { note("Изменены DNS или «свои адреса»: ядро перезапускается"); stopCore(keepNumber = true) }
        if (core == null) startCore(options, signature)
        try { load(plan, apps) }
        catch (e: Exception) {
            note("Изменение на ходу не удалось (${e.message ?: e.javaClass.simpleName}): ядро перезапускается")
            stopCore(keepNumber = true)
            startCore(options, signature)
            load(plan, apps)
        }
        // Посредники прежних серверов закрываются только после замены правил.
        relays.retain(relayedNow)
        val controller = core ?: error("Ядро остановлено")
        running = true
        val remote = (exits + siteExits).count { e -> !e.dead && !e.direct }
        val mode = if (options.smartDns.isEmpty()) "серверов: $remote"
            else "Smart DNS: ${options.smartDns.joinToString(", ") { it.policy.providerId }} · серверов: $remote"
        if (dead) {
            val reason = problems.values.firstOrNull() ?: "Нет пригодного сервера"
            sessionState.update { it.copy(phase = AppRoutesPhase.BLOCKED, tapped = true, settings = AppRouteEnv.signature(options),
                message = "$reason. Приложения туннеля без сети, напрямую они не выходят. Исправьте карточки и нажмите «Применить» или «Выключить»") }
            foreground("Сеть приложений из карточек закрыта")
        } else {
            sessionState.update { it.copy(phase = AppRoutesPhase.ON, message = "Приложений: ${ownerOf.size} · $mode", tapped = true, settings = AppRouteEnv.signature(options), suggest = emptyMap()) }
            foreground("Приложений: ${ownerOf.size} · $mode")
        }
        startStats(number, controller, exits.indices.associate { exits[it].tag to exitCards[it] })
        startMonitor(number, probes, exits, exitCards, siteExits, siteCards, options.smartDns)
    }

    /** Запускает ядро только с неизменной частью: без карточек оно не выпускает ничего. */
    private fun startCore(options: AppRouteOptions, signature: String) {
        val descriptor = newTee()
        XrayAssets.prepare(this)
        val controller = Libv2ray.newCoreController(object : CoreCallbackHandler {
            override fun onEmitStatus(code: Long, status: String?): Long = 0
            override fun startup(): Long = 0
            override fun shutdown(): Long = 0
        })
        synchronized(coreLock) { core = controller }
        controller.registerProcessFinder(finder())
        controller.startLoop(AppRouteConfig.base(options), descriptor.fd)
        check(controller.isRunning) { "Xray не принял конфигурацию маршрутов" }
        coreSettings = signature
    }

    /** Порядок важен: сначала новые выходы, потом правила, и только затем убираются прежние. */
    private fun load(plan: AppPlan, apps: Map<Int, String>) = synchronized(coreLock) {
        val controller = core ?: error("Ядро остановлено")
        val kept = liveExits.filter { it in plan.outbounds }
        plan.outbounds.forEach { (tag, json) ->
            if (tag in liveExits) return@forEach
            try { controller.addExit(json.toString()) }
            catch (e: Exception) {
                // Негодный профиль закрывает только свои приложения.
                note("Выход не создан: ${AppRoutes.redact(e.message ?: e.javaClass.simpleName)}")
                controller.addExit(JSONObject().put("tag", tag).put("protocol", "blackhole").toString())
            }
            liveExits += tag
        }
        plan.inbounds.forEach { (tag, json) -> if (tag !in liveEntries) { controller.addEntry(json.toString()); liveEntries += tag } }
        controller.replaceRules(plan.routing.toString())
        val gone = liveExits.filter { it !in plan.outbounds }
        gone.forEach { controller.removeExit(it); liveExits -= it }
        liveEntries.filter { it !in plan.inbounds }.forEach { controller.removeEntry(it); liveEntries -= it }
        // Приложение, сменившее путь, не должно доживать на прежнем общем выходе.
        var closed = 0L
        AppDiff.moved(liveApps, apps).forEach { uid -> kept.forEach { tag -> closed += controller.closeUidConnections(tag, uid.toLong()) } }
        if (liveApps.isNotEmpty()) note("Изменено на ходу: убрано выходов ${gone.size}, оставлено ${kept.size}" +
            if (closed > 0) ", оборвано соединений приложения $closed" else "")
        liveApps = apps
    }

    private fun owner(connectivity: ConnectivityManager, udp: Boolean, sourceIp: String?, sourcePort: Int, destinationIp: String?, destinationPort: Int): Int =
        ms.contour.scope.XrayProcessOwner.find(connectivity, udp, sourceIp, sourcePort.toLong(), destinationIp, destinationPort.toLong())

    private fun finder(): libv2ray.ProcessFinder {
        val connectivity = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val seen = object : LinkedHashMap<String, Int>(64, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Int>) = size > 2048
        }
        return object : libv2ray.ProcessFinder {
            override fun findProcessByConnection(network: String?, sourceIp: String?, sourcePort: Long, destinationIp: String?, destinationPort: Long): Long {
                val udp = network.orEmpty().startsWith("udp", true)
                val key = "$udp $sourceIp $sourcePort $destinationIp $destinationPort"
                synchronized(seen) { seen[key] }?.let { return it.toLong() }
                val uid = ms.contour.scope.XrayProcessOwner.find(connectivity, udp, sourceIp, sourcePort, destinationIp, destinationPort)
                // Правила спрашивают приложение несколько раз: соединение учитывается один раз.
                val first = synchronized(seen) { seen.put(key, uid) == null }
                if (first && destinationPort != 53L) {
                    val packages = uidPackages[uid]
                    count(uidCards[uid])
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
                    if (ownCapture) CaptureHub.session?.let { session ->
                        session.flush()
                        sessionState.update { it.copy(recording = AppRecording(true, session.written, session.writtenBytes)) }
                    }
                    exitPackages.forEach { (tag, packages) ->
                        // Счётчики Xray отдаются приращениями. Если сервер общий, объём общий для его приложений.
                        val used = synchronized(coreLock) {
                            if (number != generation || core !== controller) null
                            else controller.queryStats(tag, "uplink") to controller.queryStats(tag, "downlink")
                        } ?: return@forEach
                        val (up, down) = used
                        if (up > 0 || down > 0) sessionState.update { s -> s.copy(traffic = s.traffic + packages.associateWith { p ->
                            val old = s.traffic[p] ?: AppTraffic()
                            old.copy(up = old.up + up, down = old.down + down)
                        }) }
                    }
                }
            } catch (_: InterruptedException) { }
        }, "ContourScopeAppRouteStats").also { it.start() }
    }

    private fun checkMany(checked: List<AppExit>, probes: List<AppProbe>, hints: List<List<ServiceTarget>>): Map<Int, ExitCheck> {
        val key = AppServiceChecks.networkKey(this); ServiceQuality.begin(key)
        val wanted = checked.indices.filter { !checked[it].dead && it < probes.size && (!checked[it].direct || hints.getOrNull(it).orEmpty().isNotEmpty()) }
        if (wanted.isEmpty()) return emptyMap()
        val pool = Executors.newFixedThreadPool(minOf(PARALLEL_CHECKS, wanted.size))
        return try {
            val done = pool.invokeAll(wanted.map { i -> java.util.concurrent.Callable { i to AppRouteProbe.checkExit(i, probes[i], hints.getOrNull(i).orEmpty(), checked[i].serverId, key, checked[i].direct) } })
            done.associate { it.get() }
        } finally { pool.shutdownNow() }
    }

    /** Периодический контроль каждого выхода и замена отказавшего сервера. */
    private fun startMonitor(number: Int, probes: List<AppProbe>, exits: List<AppExit>, exitCards: List<List<String>>,
                             siteExits: List<AppExit>, siteCards: List<List<String>>, smartDns: List<AppSmartDnsRuntime>) {
        wake.drainPermits()
        val snapshot = cards.toList()
        monitor = Thread({
            try {
                if (probes.isNotEmpty()) {
                    val direct = AppRouteProbe.exitIp(null).first?.first.orEmpty()
                    if (number == generation && direct.isNotEmpty()) sessionState.update { it.copy(directIp = direct) }
                }
                while (number == generation) {
                    val down = mutableListOf<Long>()
                    // Серверов может быть много: проверяются по нескольку сразу, иначе круг затянулся бы.
                    val results = checkMany(exits + siteExits, probes, AppServiceChecks.plan(snapshot, exitCards, siteCards))
                    val dnsHealth = AppSmartDnsHealth.checkSmartCards(this, snapshot, smartDns, PARALLEL_CHECKS)
                    if (number != generation) return@Thread
                    exits.forEachIndexed { i, exit ->
                        if (number != generation) return@Thread
                        val id = sessionState.value.health[exitCards[i].first()]?.serverId ?: return@forEachIndexed
                        if (exit.dead) { down += id; return@forEachIndexed }
                        if (exit.direct) {
                            sessionState.update { s -> s.copy(health = s.health + exitCards[i].associateWith {
                                val dns = dnsHealth[it]
                                val policy = snapshot.firstOrNull { card -> card.id == it }?.smartDns
                                CardHealth(id, if (policy != null) dns?.ok else true,
                                    (if (policy != null) dns?.text ?: "DoH ещё не проверен" else "Напрямую, без сервера") +
                                    results[i]?.text.orEmpty().let { if (it.isEmpty()) "" else " · $it" }, System.currentTimeMillis()) }) }
                            return@forEachIndexed
                        }
                        val result = results[i] ?: return@forEachIndexed
                        val before = sessionState.value.health[exitCards[i].first()]?.ok
                        sessionState.update { s -> s.copy(health = s.health + exitCards[i].associateWith { CardHealth(id, result.ok, result.text + if (exit.quicVerified) " · QUIC подтверждён" else "", System.currentTimeMillis()) }) }
                        if (before != result.ok) note("${exitCards[i].joinToString("+")}: ${result.text}")
                        if (watch.report(id, result.ok)) down += id
                    }
                    // Серверы сайтов-исключений только проверяются: замену выбирает пользователь.
                    siteExits.forEachIndexed { i, exit ->
                        if (number != generation) return@Thread
                        val result = results[exits.size + i] ?: return@forEachIndexed
                        sessionState.update { s -> s.copy(siteHealth = s.siteHealth + siteCards[i].associateWith { card ->
                            CardHealth(s.siteHealth[card]?.serverId ?: 0, result.ok, result.text, System.currentTimeMillis()) }) }
                    }
                    if (down.isNotEmpty() && number == generation && failover(number, down, snapshot)) return@Thread
                    if (number == generation && rotate(number, snapshot, down.toSet())) return@Thread
                    if (number == generation && quicProof.check(this, synchronized(coreLock) { core }, exits, results)) { worker.execute { if (number == generation) guarded { pauseWatch(); sync() } }; return@Thread }
                    wake.tryAcquire(if (watch.suspicious()) 10L else 45L, TimeUnit.SECONDS)
                    wake.drainPermits()
                }
            } catch (_: InterruptedException) {
            } catch (e: Exception) { note("Контроль остановлен: ${e.message ?: e.javaClass.simpleName}") }
        }, "ContourScopeAppRouteMonitor").also { it.start() }
    }

    /** Подбирает замену отказавшим серверам. true — запрошен перезапуск ядра с новым выбором. */
    private fun failover(number: Int, down: List<Long>, snapshot: List<AppRoute>): Boolean {
        val engine = UceEngine.get(this)
        // Без основной сети серверы не виноваты и не заменяются.
        if (!engine.online() || AppRouteProbe.exitIp(null).first == null) { note("Нет основной сети: серверы не меняются"); watch.clear(); return false }
        if (limiter.waitMs() > 0) return false
        val now = System.currentTimeMillis()
        val choice = HashMap<String, Long>()
        val checked = HashMap<Long, Boolean>()
        val pool = engine.db.candidates(forApps = true)
        val qualityNetwork = AppServiceChecks.networkKey(this)
        for (card in snapshot) {
            val active = sessionState.value.health[card.id]?.serverId ?: continue
            if (active !in down || active == AppRoutes.DIRECT) continue
            failed[active] = now + AppReserve.RETRY_MS
            val excluded = failed.filterValues { it > now }.keys
            val next = AppReserve.candidates(card, engine.server(card.serverId), pool, excluded) { id -> ServiceQuality.preference(qualityNetwork, id, AppServiceChecks.targets(card)) }.firstOrNull { id ->
                if (number != generation) return false
                checked.getOrPut(id) { usable(engine, id) }
            }
            if (next != null) choice[card.id] = next
        }
        if (number != generation) return false
        if (choice.isEmpty()) {
            note("Замены нет: приложения остаются в туннеле и напрямую не выходят")
            AppPreflight.suggest(engine, snapshot, current, failed.filterValues { it > now }.keys) { usable(engine, it) }.let { offer -> if (number == generation) sessionState.update { it.copy(suggest = offer) } }
            return false
        }
        limiter.attempt()
        switchTo(number, choice, "замена сервера") { down.forEach { watch.forget(it) } }
        return true
    }

    /** Смена по расписанию между отмеченными серверами. true — запрошен перезапуск ядра. */
    private fun rotate(number: Int, snapshot: List<AppRoute>, down: Set<Long>): Boolean {
        val now = SystemClock.elapsedRealtime()
        val due = snapshot.filter { it.rotateMinutes > 0 && it.chain().size > 1 && now - (since[it.id] ?: now) >= it.rotateMinutes * 60_000L }
        if (due.isEmpty()) return false
        val engine = UceEngine.get(this)
        if (!engine.online() || AppRouteProbe.exitIp(null).first == null) return false
        val excluded = failed.filterValues { it > System.currentTimeMillis() }.keys
        val choice = HashMap<String, Long>()
        val checked = HashMap<Long, Boolean>()
        for (card in due) {
            // Если ни один другой сейчас не отвечает, следующая попытка — через тот же промежуток.
            since[card.id] = now
            val active = sessionState.value.health[card.id]?.serverId ?: continue
            if (active in down) continue
            val next = AppReserve.rotation(card.chain(), active, excluded).firstOrNull { id ->
                if (number != generation) return false
                checked.getOrPut(id) { usable(engine, id) }
            }
            if (next != null) choice[card.id] = next
        }
        if (number != generation || choice.isEmpty()) return false
        switchTo(number, choice, "смена по расписанию")
        return true
    }

    private fun switchTo(number: Int, choice: Map<String, Long>, why: String, before: () -> Unit = {}) {
        worker.execute {
            if (number != generation) return@execute
            guarded {
                choice.forEach { (pkg, id) -> note("$pkg: $why ${current[pkg]} → $id"); current[pkg] = id; since[pkg] = SystemClock.elapsedRealtime() }
                before()
                // Адрес отказавшего сервера разрешается заново, если к нему вернутся.
                addresses.keys.retainAll(current.values.toSet())
                pauseWatch()
                sync()
            }
        }
    }

    /** Классический прокси проверяется напрямую до переключения; профиль Xray проверит уже туннель. */
    private fun usable(engine: UceEngine, id: Long): Boolean {
        val server = engine.server(id) ?: return false
        if (server.blocked || !AppRoutes.supported(server.protocol) || server.engine == Engine.SINGBOX && !server.userProvided) return false
        val result = runCatching { runBlocking { engine.checkClassic(server) } }.getOrElse { return false } ?: return true
        engine.db.record(server.id, result); engine.changed()
        // Прокси, ответивший только на обычный HTTP, приложению не замена.
        return result.outcome == Outcome.SUCCESS && result.https != false
    }

    private fun freePort() = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }

    private fun count(packages: List<String>?) = sessionState.update { s ->
        if (packages == null) s.copy(unknown = s.unknown + 1)
        else s.copy(traffic = s.traffic + packages.associateWith { p ->
            val old = s.traffic[p] ?: AppTraffic()
            old.copy(connections = old.connections + 1)
        })
    }

    /** Останавливает проверки и счётчики прежнего набора карточек. Ядро и соединения не трогаются. */
    private fun pauseWatch() {
        generation++
        val thread = monitor
        monitor = null
        thread?.interrupt()
        poller?.interrupt(); poller?.join(1000); poller = null
    }

    /** Останавливает ядро и проверки. Интерфейс VPN остаётся открытым. */
    private fun stopCore(keepNumber: Boolean = false) {
        if (!keepNumber) pauseWatch()
        synchronized(coreLock) {
            core?.let { c -> runCatching { if (c.isRunning) c.stopLoop() }; runCatching { c.registerProcessFinder(null) } }
            core = null
            liveExits.clear(); liveEntries.clear()
            liveApps = emptyMap()
        }
    }

    private fun closeTunnel() {
        stopRecording()
        if (inspector) { inspector = false; TlsInspectorHub.setEnabled(false) }
        dropTee()
        recordFilter = null
        recordSet = null
        relays.clear()
        runCatching { tun?.close() }
        tun = null
        tunApps = emptySet()
    }

    private fun finish(message: String) {
        stopCore(); closeTunnel(); running = false; AppDomains.flush()
        sessionState.value = AppRoutesState(AppRoutesPhase.OFF, message)
        stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
    }

    private fun foreground(text: String) {
        val manager = getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "Маршруты по приложениям", NotificationManager.IMPORTANCE_LOW))
        val stop = PendingIntent.getService(this, 1, Intent(this, AppRouteService::class.java).setAction(ACTION_STOP).putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, sessionTicket), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        startForeground(NOTIFICATION, Notification.Builder(this, CHANNEL).setSmallIcon(ms.contour.scope.R.drawable.ic_contour_notification)
            .setContentTitle("«Контур» · маршруты по приложениям").setContentText(text).setOngoing(true)
            .addAction(Notification.Action.Builder(null, "Выключить", stop).build()).build())
    }

    override fun onRevoke() {
        if (ms.contour.scope.vpn.session.VpnSessionManager.owns(ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES, sessionTicket)) {
            AppRouteAutostart.set(this, false)
        }
        ++startSequence
        worker.execute { finish("VPN отключён системой") }
    }

    override fun onDestroy() {
        destroyed = true
        ++startSequence
        worker.execute {
            stopCore(); closeTunnel(); running = false
            if (sessionState.value.phase != AppRoutesPhase.ERROR) sessionState.value = AppRoutesState()
        }
        worker.shutdown()
        super.onDestroy()
    }

    companion object {
        const val ACTION_START = "ms.contour.scope.approutes.START"
        const val ACTION_STOP = "ms.contour.scope.approutes.STOP"
        const val ACTION_RETURN = "ms.contour.scope.approutes.RETURN"
        private const val EXTRA_PKG = "pkg"
        const val ACTION_CHECK = "ms.contour.scope.approutes.CHECK"
        const val ACTION_RECORD_START = "ms.contour.scope.approutes.RECORD_START"
        const val ACTION_RECORD_STOP = "ms.contour.scope.approutes.RECORD_STOP"
        const val ACTION_INSPECTOR_START = "ms.contour.scope.approutes.INSPECTOR_START"
        const val ACTION_INSPECTOR_STOP = "ms.contour.scope.approutes.INSPECTOR_STOP"
        private const val PARALLEL_CHECKS = 4
        private const val CHANNEL = "contour.approutes"
        private const val NOTIFICATION = 4871
        private val _state = MutableStateFlow(AppRoutesState())
        val state = _state.asStateFlow()

        init {
            ms.contour.scope.vpn.session.VpnSessionManager.appRoutesRunning = { active }

        }

        internal fun slotPhase(phase: AppRoutesPhase) = when (phase) {
            AppRoutesPhase.OFF -> ms.contour.scope.vpn.session.VpnPhase.IDLE
            AppRoutesPhase.STARTING -> ms.contour.scope.vpn.session.VpnPhase.STARTING
            AppRoutesPhase.ON -> ms.contour.scope.vpn.session.VpnPhase.ACTIVE
            AppRoutesPhase.BLOCKED -> ms.contour.scope.vpn.session.VpnPhase.BLOCKED
            AppRoutesPhase.ERROR -> ms.contour.scope.vpn.session.VpnPhase.ERROR
        }
        @Volatile private var reportTicket = 0L
        @Volatile private var running = false

        private val events = ArrayDeque<String>()
        private fun note(text: String) {
            val line = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date()) + " " + text.take(300)
            synchronized(events) { events.addLast(line); while (events.size > 200) events.removeFirst() }
        }
        fun journal(): List<String> = synchronized(events) { events.toList() }

        val active: Boolean get() = running || _state.value.phase == AppRoutesPhase.STARTING

        fun start(context: Context) = ms.contour.scope.vpn.session.VpnSessionManager.startAppRoutes(context)

        /** Команды работающему туннелю: запись и TLS-инспектор. */
        fun command(context: Context, action: String) { if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(action).putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, reportTicket)) }

        /** Вернуть одно приложение на основной сервер, не трогая остальные. */
        fun returnPrimary(context: Context, pkg: String) {
            if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(ACTION_RETURN).putExtra(EXTRA_PKG, pkg).putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, reportTicket))
        }

        /** Внеочередная проверка всех выходов. */
        fun checkNow(context: Context) { if (active) context.startService(Intent(context, AppRouteService::class.java).setAction(ACTION_CHECK).putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, reportTicket)) }

        /** Вызывается и другими VPN-режимами «Контур»: системный VPN у Android один. */
        @JvmStatic fun stop(context: Context) {
            ms.contour.scope.vpn.session.VpnSessionManager.stopAppRoutes(context)
        }
    }
}
