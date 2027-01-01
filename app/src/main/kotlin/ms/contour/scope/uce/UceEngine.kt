package ms.contour.scope.uce

import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.withContext
import java.net.InetAddress
import java.net.Proxy

/** Единая точка входа: база, источники, сканер и подключения. Живёт вместе с процессом приложения. */
class UceEngine private constructor(internal val context: Context) {
    private val cipher = KeystoreSecretCipher(context)
    val db = UceDatabase(context, cipher)
    val config = UceConfig(db, cipher)
    val registry = SourceRegistry(db) { context.assets.open("uce/registry.json").use { it.readBytes().toString(Charsets.UTF_8) } }
    val targets = TargetManager({ config.customTargets }, { config.disabledTargets })
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val fetcher = SourceFetcher()
    private val engineProbe = AndroidEngineProbe(context)

    private val _scan = MutableStateFlow(ScanProgress())
    val scan = _scan.asStateFlow()
    private val _journal = MutableStateFlow<List<String>>(emptyList())
    val journal = _journal.asStateFlow()
    /** Счётчик изменений базы для обновления экранов без перерисовки на каждую проверку. */
    private val _revision = MutableStateFlow(0L)
    val revision = _revision.asStateFlow()
    @Volatile var gateway: LocalGateway? = null; private set
    @Volatile private var referenceIp = ""
    private var scanner: Scanner? = null
    private val scanOperation = OperationJob(scope)
    @Volatile private var registeredScanTask = 0L
    private var monitorJob: Job? = null
    @Volatile var migration: MigrationReport? = null; private set

    fun log(text: String) {
        val stamp = java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.US).format(java.util.Date())
        _journal.update { (listOf("$stamp  $text") + it).take(200) }
    }

    fun changed() { _revision.update { it + 1 } }

    /** Вызывается из фонового потока при первом открытии. */
    @Synchronized fun prepare() {
        registry.all()
        if (Migration.needed(db)) {
            try {
                migration = Migration.run(db, registry, Migration.readLegacy(context))
                log("Перенос данных: серверов ${migration!!.servers}, чёрный список ${migration!!.blocked}, пропущено ${migration!!.skipped}")
            } catch (e: Exception) { log("Перенос данных не выполнен и будет повторён: ${e.javaClass.simpleName}") }
        }
        else runCatching { syncLegacyKeys() }.onFailure { log("Находки комбайна ключей не перенесены: ${it.javaClass.simpleName}") }
        runCatching { Migration.migrateSettings(db, Migration.readLegacySettings(context)) }
            .onSuccess { if (it > 0) log("Перенесено настроек комбайна: $it") }
            .onFailure { log("Настройки комбайна не перенесены и будут перенесены при следующем запуске") }
        runCatching { Migration.syncRetiredProfiles(context, db) }
            .onFailure { log("Сохранённые серверы общего профиля не скопированы; повторю при следующем открытии") }
        db.prune(); changed()
    }

    /** Ключи, найденные комбайном после прошлого открытия центра; удалённые ранее записи не возвращаются. */
    private fun syncLegacyKeys() {
        val since = db.setting("legacy.sync")?.toLongOrNull() ?: db.setting("migration.v1")?.toLongOrNull() ?: 0
        val now = System.currentTimeMillis()
        val fresh = ms.contour.scope.keys.KeyStore.load(context).filter { it.foundAt > since }
            .mapNotNull { key -> LinkParser.parse(key.link, "keyhub", false)?.copy(name = key.name.ifBlank { key.host }) }
        if (fresh.isNotEmpty()) log("Из комбайна ключей добавлено: ${db.insert(fresh)}")
        db.putSetting("legacy.sync", now.toString())
    }

    fun server(id: Long): ServerRecord? = db.byId(id)

    // ---------- сеть ----------
    private val connectivity get() = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager

    fun physicalNetwork(): Network? = connectivity.allNetworks.firstOrNull { n ->
        val caps = connectivity.getNetworkCapabilities(n) ?: return@firstOrNull false
        !caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN) && caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
    }

    fun vpnPresent(): Boolean = connectivity.getNetworkCapabilities(connectivity.activeNetwork)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true

    /** Идентичность активной и физической сети; не меняет системную маршрутизацию. */
    private fun scanNetworkStamp(): String {
        val cm = connectivity
        val active = cm.activeNetwork
        val physical = physicalNetwork()
        fun stamp(network: Network?): String {
            if (network == null) return "-"
            val caps = cm.getNetworkCapabilities(network)
            return listOf(network.networkHandle, caps?.hasTransport(NetworkCapabilities.TRANSPORT_VPN),
                caps?.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)).joinToString("|")
        }
        return stamp(active) + ";" + stamp(physical)
    }

    fun online(): Boolean = connectivity.allNetworks.any {
        connectivity.getNetworkCapabilities(it)?.let { c -> c.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) && !c.hasTransport(NetworkCapabilities.TRANSPORT_VPN) } == true
    }

    /** Выходной IP маршрута, по которому сейчас идут проверки (при стороннем VPN это его адрес, а не адрес провайдера). */
    private fun directExitIp(dialer: ProxyDialer? = null): String {
        for (target in targets.pick(TargetCategory.EXIT_IP, 3)) {
            val response = runCatching { ProxyClient.fetch(null, target.url, 5000, dialer = dialer) }.getOrNull()
            targets.reportDirect(target, response?.code == 200)
            response?.takeIf { it.code == 200 }?.let { TargetManager.parseExit(it.body) }?.let { return it.first }
        }
        return ""
    }

    fun diagnoseMassFailure(quiet: Boolean = false): MassFailureCause = diagnoseRoute(quiet, null)
    private fun diagnoseRoute(quiet: Boolean, bound: ScanNetworkBinding?): MassFailureCause {
        val dialer = bound?.dialer
        val dns = runCatching { if (dialer == null) InetAddress.getAllByName("www.gstatic.com") else dialer.resolve("www.gstatic.com") }.isSuccess
        val codes = targets.pick(TargetCategory.CONNECTIVITY, 2).map { target ->
            val code = runCatching { ProxyClient.fetch(null, target.url, 5000, dialer = dialer).code }.getOrDefault(0)
            targets.reportDirect(target, code == target.expectCode)
            code to target.expectCode
        }
        return MassFailureAnalyzer.analyze(NetworkProbe(bound?.available() ?: online(), dns, if (bound != null) false else vpnPresent(), codes)).also { if (!quiet) log("Диагностика массовых отказов: ${it.title}") }
    }

    /** Самопроверка тестовых ресурсов напрямую. */
    fun checkTargets(): List<Pair<TestTarget, Int>> = targets.all().filter { it.enabled }.map { target ->
        val code = runCatching { ProxyClient.fetch(null, target.url, 6000).code }.getOrDefault(0)
        targets.reportDirect(target, code == target.expectCode)
        target to code
    }

    private fun validators(bound: ScanNetworkBinding? = null, reference: () -> String = { if (vpnPresent()) "" else referenceIp }): (Engine) -> ServerValidator {
        val dialer = bound?.dialer
        val proxy = ProxyValidator(targets, { config.timeoutMs }, reference, resolver = dialer?.resolve ?: InetAddress::getAllByName,
            dialer = dialer, networkAvailable = { bound?.available() ?: true })
        val engine = EngineValidator(engineProbe) { config.timeoutMs }
        // The native engine probe cannot yet prove an explicit physical binding under a foreign VPN.
        val deferred = ServerValidator { CheckResult(Outcome.INCONCLUSIVE, reason = "Прямая проверка ядра при VPN не подтверждена") }
        return { if (it == Engine.NATIVE) proxy else if (bound != null && (vpnPresent() || connectivity.activeNetwork != bound.network)) deferred else engine }
    }

    /** Прямая проверка классического прокси («Контур» в туннель приложений не входит). null — нужен движок. */
    suspend fun checkClassic(server: ServerRecord): CheckResult? =
        if (server.engine == Engine.NATIVE) validators()(Engine.NATIVE).check(server) else null

    private fun resources(): ResourceSample {
        val runtime = Runtime.getRuntime()
        val free = runtime.maxMemory() - (runtime.totalMemory() - runtime.freeMemory())
        val battery = context.getSystemService(Context.BATTERY_SERVICE) as BatteryManager
        val thermal = if (Build.VERSION.SDK_INT >= 29) (context.getSystemService(Context.POWER_SERVICE) as PowerManager).currentThermalStatus else 0
        val openFiles = java.io.File("/proc/self/fd").list()?.size ?: 0
        val wall = android.os.SystemClock.elapsedRealtime(); val cpu = android.os.Process.getElapsedCpuTime()
        val load = if (cpuAt == 0L || wall <= cpuAt) 0.0 else (cpu - cpuTime).toDouble() / (wall - cpuAt) / runtime.availableProcessors()
        cpuAt = wall; cpuTime = cpu
        return ResourceSample(free, battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY), battery.isCharging, thermal, online(), openFiles, load)
    }

    private var cpuAt = 0L
    private var cpuTime = 0L

    // ---------- сканирование ----------
    val scanning: Boolean get() = scanOperation.busy
    fun activity(id: Long): ServerStatus? = if (scanning) scanner?.activity(id) else null

    /** Очищает базу серверов и статистику источников; сами источники и чёрный список остаются. */
    fun clearBase(keepOwn: Boolean): Int {
        require(!scanning) { "Сначала остановите сканер" }
        require(!connectionActive) { "Сначала отключите подключение" }
        val removed = db.clearServers(keepOwn)
        registry.all().forEach { registry.save(it.copy(fetchedAt = 0, httpStatus = 0, received = 0, unique = 0, checked = 0, working = 0, errors = 0, lastError = "", etag = "", lastModified = "", importKey = "")) }
        log("База очищена: удалено $removed"); changed()
        return removed
    }

    data class RouteAddresses(val interfaceIp: String, val vpnIp: String, val externalIp: String, val vpnActive: Boolean)

    /** Адреса пути, по которому идут проверки. Вызывать из фонового потока. */
    fun routeAddresses(refresh: Boolean): RouteAddresses {
        fun address(network: Network?) = network?.let { connectivity.getLinkProperties(it) }?.linkAddresses
            ?.map { it.address }?.filterNot { it.isLinkLocalAddress || it.isLoopbackAddress }
            ?.sortedBy { if (it is java.net.Inet4Address) 0 else 1 }?.firstOrNull()?.hostAddress.orEmpty()
        val vpn = connectivity.allNetworks.firstOrNull { connectivity.getNetworkCapabilities(it)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true }
        if (refresh) referenceIp = directExitIp()
        return RouteAddresses(address(physicalNetwork()), address(vpn), referenceIp, vpnPresent())
    }

    private fun load(source: Source, protocols: Set<Protocol>, bound: ScanNetworkBinding?): SourceLoad {
        val key = SourceImportCache.key(source, protocols)
        val conditional = SourceImportCache.usable(source, key)
        val selectedFetcher = bound?.let { SourceFetcher(http = ms.contour.scope.network.SafeHttp.onNetwork(it.network)) } ?: fetcher
        if (bound != null && !bound.available()) return SourceLoad(source, 0, emptySequence(), 0, "Выбранная сеть недоступна", inconclusive = true)
        val result = selectedFetcher.fetch(source.url, !source.builtIn,
            etag = if (conditional) source.etag else "", lastModified = if (conditional) source.lastModified else "")
        if (bound != null && !bound.available()) return SourceLoad(source, 0, emptySequence(), result.elapsedMs, "Сеть изменилась", inconclusive = true)
        val items = LinkParser.extract(result.body, source.defaultProtocol)
            .mapNotNull { LinkParser.parse(it, source.id, false) }
        return SourceLoad(source, result.status, items, result.elapsedMs, result.error,
            result.etag, result.lastModified, key)
    }

    @Synchronized private fun storeBatch(batch: List<ServerRecord>): List<Long> {
        val before = db.maxId()
        db.insert(batch)
        return db.idsAfter(before)
    }

    fun startScan(sources: List<Source>, existing: LongArray = LongArray(0), verify: Boolean = true): Boolean =
        launchScan("Запуск") { id -> runScan(sources, existing, verify, id) }

    private fun launchScan(stage: String, action: suspend (Long) -> Unit): Boolean {
        var taskId = 0L
        var failed = false
        return scanOperation.start(onFinished = {
            scanner = null
            _scan.update { it.copy(running = false, paused = false, active = 0, queued = 0) }
            changed()
            UceService.sync(context, false)
        }, onAccepted = { job ->
            taskId = ms.contour.scope.core.TaskCenter.start(ms.contour.scope.core.TaskCenter.Kind.UCE_SCAN,
                "Сканирование серверов",stage) { job.cancel() }
            registeredScanTask = taskId
        }, onOutcome = { cause ->
            val tasks = ms.contour.scope.core.TaskCenter
            val state = when {
                cause is CancellationException -> ms.contour.scope.core.TaskCenter.State.CANCELLED
                cause != null || failed -> ms.contour.scope.core.TaskCenter.State.FAILED
                else -> ms.contour.scope.core.TaskCenter.State.DONE
            }
            tasks.finish(taskId,state,if(state == ms.contour.scope.core.TaskCenter.State.DONE)
                "Проверено ${_scan.value.checked} · рабочих ${_scan.value.working}" else _scan.value.stage)
            if (registeredScanTask == taskId) registeredScanTask = 0L
        }) {
            _scan.value = ScanProgress(running = true, stage = stage)
            UceService.sync(context, true)
            try {
                currentCoroutineContext().ensureActive()
                action(taskId)
            } catch (cancel: CancellationException) {
                throw cancel
            } catch (error: Exception) {
                failed = true
                log("Ошибка подготовки сканера: ${error.javaClass.simpleName}")
                _scan.update { it.copy(stage = it.stage.takeIf { stage -> stage == "Нет доступной прямой сети" || stage == "Прямой маршрут недоступен" } ?: "Не удалось выполнить сканирование") }
            }
        }
    }

    private suspend fun runScan(sources: List<Source>, existing: LongArray, verify: Boolean, taskId: Long) {
        val bound = if (config.scanDirect) ScanNetworkBinding.select(connectivity) else null
        if (config.scanDirect && bound == null) {
            log("Нет однозначной доступной физической сети для прямой проверки. Выбери системный маршрут или подключи сеть.")
            _scan.update { it.copy(stage = "Нет доступной прямой сети") }
            throw IllegalStateException("Нет доступной прямой сети")
        }
        var scanReference = ""
        log("Маршрут сканера: " + (bound?.label ?: "Системный"))
        var reported: MassFailureCause? = null
        var preflight = true
        // В журнал попадает первоначальная проверка и смена причины, а не каждый отказ.
        val guard = FailureGuard { diagnoseRoute(quiet = true, bound = bound).also { cause ->
            if (cause != reported) {
                reported = cause
                log((if (preflight) "Предварительная проверка сети: " else "Проверка сети сканера: ") +
                    (if (preflight && cause == MassFailureCause.SERVERS) "Контрольные ресурсы доступны" else cause.title))
            }
        } }
        var lastRevision = 0L
        var lastSample = 0L; var factor = 1.0
        val resourceLock = Any()
        var scanStamp: String? = null
        val routeLock = Any()
        fun currentStamp(): String = synchronized(routeLock) {
            val value = scanNetworkStamp() + (bound?.let { ";bound:${it.network.networkHandle}:${it.available()}" } ?: "")
            if (scanStamp != null && scanStamp != value) {
                referenceIp = ""; scanReference = ""
                log("Сеть сканера изменилась, проверяем маршрут заново")
            }
            scanStamp = value
            value
        }
        val protocols = config.scanProtocols
        val current = Scanner(
            config.limits, { runInterruptible(Dispatchers.IO) { load(it, protocols, bound) } }, ::storeBatch, db::byId,
            validators(bound) { if (bound != null || !vpnPresent()) scanReference else "" },
            record = { server, result -> db.record(server.id, result) },
            sourceDone = { source -> val (checked, working) = db.sourceResults(source.id); registry.recordFetch(source, checked, working) },
            governor = { synchronized(resourceLock) {
                val now = System.currentTimeMillis()
                if (now - lastSample > 3000) { lastSample = now; factor = ResourceGovernor.factor(resources()) }
                factor
            } },
            onProgress = { p -> _scan.value = p; val now = System.currentTimeMillis(); if (now - lastRevision > 2000 || !p.running) {
                lastRevision = now; changed()
                ms.contour.scope.core.TaskCenter.progress(taskId, if (p.planned > 0 && !p.loading) p.completed.toFloat()/p.planned else -1f,
                    "${p.stage} · проверено ${p.checked} · рабочих ${p.working}")
            } },
            networkStamp = ::currentStamp,
            filterResult = { result -> guard.filter(result, currentStamp()) }
        )
        scanner = current
        _scan.value = ScanProgress(running = true, stage = "Запуск", sourcesTotal = sources.size)
        currentCoroutineContext().ensureActive()
        try {
            val cause = runInterruptible(Dispatchers.IO) {
                val checked = guard.prepare(currentStamp())
                scanReference = directExitIp(bound?.dialer)
                if (bound == null) referenceIp = scanReference
                preflight = false
                checked
            }
            if (bound != null && cause in setOf(MassFailureCause.NO_INTERNET, MassFailureCause.DNS, MassFailureCause.ROUTING)) {
                log("Прямая сеть не подтверждена: ${cause.title}. Серверы и источники не штрафуются.")
                _scan.update { it.copy(stage = "Прямой маршрут недоступен") }
                throw IllegalStateException("Прямой маршрут недоступен")
            }
            currentCoroutineContext().ensureActive()
            log("Сканирование: источников ${sources.size}, на перепроверку ${existing.size}" + if (vpnPresent()) " · внимание: активен VPN" else "")
            current.run(sources, existing, protocols, verify)
            log("Сканирование завершено: проверено ${_scan.value.checked}, рабочих ${_scan.value.working}")
        } catch (e: CancellationException) { log("Сканирование остановлено"); throw e
        } catch (e: Exception) { log("Ошибка сканера: ${e.javaClass.simpleName}"); throw e
        } finally {
            // Статистика проверки сохраняется и после остановки.
            runCatching {
                for (source in sources) registry.all().firstOrNull { it.id == source.id }?.let {
                    val (checked, working) = db.sourceResults(it.id); registry.recordChecks(it.id, checked, working)
                }
            }
        }
    }

    /** Preparation is part of the same operation: Stop also cancels a not-yet-started scan. */
    fun scanSources(): Boolean = launchScan("Подготовка") { taskId ->
        val now = System.currentTimeMillis()
        val (enabled, existing) = completePreparation {
            runInterruptible(Dispatchers.IO) {
                val protocols = config.scanProtocols
                SourcePriority.order(registry.all().filter { it.enabled }, db.exclusiveWorkingBySource()) to
                    (db.untested(protocols) + db.dueWorking(protocols, now)).distinct().toLongArray()
            }
        }
        val ready = enabled.filter { it.dueForFetch(now) }
        if (ready.size < enabled.size) log("Отложено после ошибок: ${enabled.size - ready.size} источн.")
        runScan(ready, existing, true, taskId)
    }

    fun recheck(category: Category, staleOnlyHours: Int = 0): Boolean {
        val stale = if (staleOnlyHours > 0) System.currentTimeMillis() - staleOnlyHours * 3_600_000L else Long.MAX_VALUE
        return startScan(emptyList(), db.ids(category, config.scanProtocols, MAX_RECHECK, stale))
    }

    fun recheckUnavailable(): Boolean = startScan(emptyList(),
        db.ids(Category.TEMP, config.scanProtocols, MAX_RECHECK) + db.ids(Category.DEAD, config.scanProtocols, MAX_RECHECK))

    fun recheck(ids: LongArray): Boolean = startScan(emptyList(), ids)

    fun pauseScan() { scanner?.pause() }
    fun resumeScan() { scanner?.resume() }
    fun stopScan() { val id = registeredScanTask; if (id > 0) ms.contour.scope.core.TaskCenter.cancel(id) else scanOperation.cancel() }

    /** Короткая фоновая перепроверка очереди; возвращает число проверенных. */
    suspend fun recheckDue(limit: Int = 25): Int = withContext(Dispatchers.IO) {
        if (scanning || !online()) return@withContext 0
        val validators = validators()
        val guard = FailureGuard(threshold = 8) { diagnoseMassFailure() }
        var count = 0
        val vpn = VpnState.read(context).active
        for (server in db.due(System.currentTimeMillis(), limit)) {
            if (server.engine != Engine.NATIVE && vpn) continue
            if (count == 0 && referenceIp.isEmpty()) referenceIp = directExitIp()
            db.record(server.id, guard.filter(validators(server.engine).check(server))); count++
        }
        if (count > 0) changed()
        count
    }

    // ---------- импорт ----------
    /** Resolve subscriptions using parsed, non-placeholder profiles, not just URI-looking text. */
    private fun importProfiles(text: String, fallback: Protocol?, limit: Int): List<ServerRecord> {
        val url = SubscriptionImport.urlOf(text)
        if (url != null) return SubscriptionImport.load(url, fallback) { address, agent -> fetcher.fetch(address, true, agent) }.take(limit)
        val decoded = SubscriptionImport.parseProfiles(text, fallback, limit)
        require(decoded.profiles.isNotEmpty() || decoded.rejected == 0) {
            "Вместо рабочего профиля получено сообщение «Ошибка импорта ключа». Проверьте источник."
        }
        return decoded.profiles
    }

    fun importText(text: String, fallback: Protocol?): Pair<Int, Int> {
        val profiles = importProfiles(text, fallback, SubscriptionImport.MAX_PROFILES)
        var added = 0
        for (chunk in profiles.chunked(200)) added += db.insert(chunk)
        changed()
        return profiles.size to added
    }

    internal fun importCloudWarp(raw: String): Long {
        val parsed = CloudWarp.importProfile(raw)
        db.insert(listOf(parsed))
        val id = requireNotNull(db.idOf(parsed.fingerprint))
        require(CloudWarp.isProfile(db.byId(id)) && db.byId(id)?.blocked == false) { "Профиль не сохранён или находится в чёрном списке" }
        changed()
        return id
    }

    fun importGeneralAux(raw:String): Pair<Long,Boolean> {
        val parsed = LinkParser.parse(raw,"general-vpn",true)
            ?: throw IllegalArgumentException("Не удалось распознать вспомогательный профиль")
        require(parsed.engine == Engine.SINGBOX &&
            !ms.contour.scope.core.SubscriptionProfileSentinel.isError(parsed.name,parsed.endpoint,parsed.protocol.wire))
        val added = db.insert(listOf(parsed)) > 0
        val id = requireNotNull(db.idOf(parsed.fingerprint))
        val stored = requireNotNull(db.byId(id))
        require(!stored.blocked) { "Профиль исключён в сканере" }
        changed()
        return id to added
    }

    data class OwnImport(val ids: List<Long>, val added: Int, val recognized: Int)

    /** Return both stored identifiers (including duplicates) and the true number of new records. */
    fun addOwn(text: String, fallback: Protocol): OwnImport {
        val parsed = importProfiles(text, fallback, if (SubscriptionImport.isSubscription(text)) SubscriptionImport.MAX_PROFILES else 200)
        val added = db.insert(parsed)
        changed()
        return OwnImport(parsed.mapNotNull { db.idOf(it.fingerprint) }.distinct(), added, parsed.size)
    }

    fun updateRegistry(): String {
        val url = config.registryUrl; val key = config.registryKey
        require(url.startsWith("https://") && key.isNotEmpty()) { "Задайте HTTPS-адрес реестра и открытый ключ издателя" }
        val data = fetcher.fetch(url, true); val signature = fetcher.fetch("$url.sig", true)
        require(data.error.isEmpty() && signature.error.isEmpty()) { "Не удалось загрузить реестр: ${data.error.ifEmpty { signature.error }}" }
        val version = registry.install(data.bytes, signature.body, key)
        changed()
        return "Установлена версия реестра $version"
    }

    // ---------- подключения ----------
    private val host = object : ConnectionHost {
        override fun candidates() = db.candidates()
        override suspend fun recheck(server: ServerRecord): CheckResult? =
            // Во время активного VPN движки не могут проверить профиль изолированно: его проверит сам транспорт.
            if (server.engine != Engine.NATIVE && VpnState.read(context).active) null else validators()(server.engine).check(server)
        override fun networkAvailable() = online()
        override fun record(server: ServerRecord, result: CheckResult) { db.record(server.id, result); changed() }
        override fun reserveChanged(ids: List<Long>) { db.replaceReserve(ids); changed() }
        override fun sessionStart(mode: UceMode, server: ServerRecord) = db.startSession(mode.title, server.protocol.wire + " " + server.endpoint)
        override fun sessionUpdate(id: Long, text: String, ended: Boolean) = db.updateSession(id, text, ended)
        override fun log(text: String) = this@UceEngine.log(text)
    }

    val connections = ConnectionManager(host, { mode ->
        if (mode == UceMode.VPN) VpnTransport(context) { VpnRelay(RELAY_PORT, "uce", config.relayPassword) } else ProxyTransport(context, { config.gateway }, targets) { gateway = it }
    }, { config.connection })

    private var connectJob: Job? = null

    @Synchronized fun connect(mode: UceMode, serverId: Long = 0) {
        if (ms.contour.scope.vpn.session.VpnSessionManager.temporaryCoreBusy()) {
            log("Идёт разовая регистрация WARP. Дождитесь завершения."); return
        }
        if (connectJob?.isActive == true) return
        UceService.sync(context, true)
        connectJob = scope.launch {
            stopMonitor()
            val server = if (serverId > 0) db.byId(serverId) else null
            val ok = try { connections.connect(mode, server) } catch (e: CancellationException) { throw e }
                catch (e: Exception) { log("Ошибка подключения: ${e.message}"); false }
            if (ok) { config.lastServerId = connections.state.value.server?.id ?: 0; config.wantedMode = mode; startMonitor() }
            changed(); UceService.sync(context, ok)
        }
    }

    fun nextServer() { scope.launch { connections.next(); changed() } }

    fun disconnect() {
        connectJob?.cancel()
        scope.launch { config.wantedMode = null; stopMonitor(); connections.disconnect(); changed(); UceService.sync(context, false) }
    }

    /** После перезапуска процесса системой: поднимает неотключённое подключение, если это разрешено настройкой. */
    fun restoreConnection() {
        scope.launch {
            runCatching {
                prepare()
                val mode = config.wantedMode
                if (config.restoreConnection && mode != null && !connectionActive) {
                    log("Восстанавливаю подключение после перезапуска приложения")
                    connect(mode, config.lastServerId)
                } else UceService.sync(context, false)
            }.onFailure { log("Подключение не восстановлено: ${it.javaClass.simpleName}") }
        }
    }

    val connectionActive: Boolean get() = connections.state.value.state.let { it != ConnectionState.DISCONNECTED && it != ConnectionState.FAILED }

    private var networkCallback: ConnectivityManager.NetworkCallback? = null
    @Volatile private var networkChanged = false

    private fun startMonitor() {
        stopMonitor()
        val callback = object : ConnectivityManager.NetworkCallback() {
            private var first = true
            override fun onAvailable(network: Network) { if (first) first = false else networkChanged = true }
            override fun onLost(network: Network) { networkChanged = true }
        }
        networkCallback = callback
        runCatching {
            connectivity.registerNetworkCallback(android.net.NetworkRequest.Builder()
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN).build(), callback)
        }
        monitorJob = scope.launch {
            var reserveAt = System.currentTimeMillis()
            var baseAt = reserveAt
            while (isActive) {
                // Такт 45 с; смена сети запускает проверку в пределах пяти секунд.
                var waited = 0
                while (waited < 45 && !networkChanged) { delay(5000); waited += 5 }
                val changedNetwork = networkChanged; networkChanged = false
                if (changedNetwork) { referenceIp = ""; log("Сеть изменилась: проверяю подключение и резерв") }
                connections.healthTick()
                // Пока служба активна, понемногу перепроверяется и остальная база: резерв, избранное, новые.
                if (System.currentTimeMillis() - baseAt > 5 * 60_000L) { baseAt = System.currentTimeMillis(); runCatching { recheckDue(5) } }
                if (changedNetwork || System.currentTimeMillis() - reserveAt > 3 * 60_000L) { reserveAt = System.currentTimeMillis(); recheckReserve() }
                changed()
                UceService.sync(context, true)
            }
        }
    }

    private suspend fun recheckReserve() {
        val activeId = connections.state.value.server?.id
        val guard = FailureGuard(threshold = 4) { diagnoseMassFailure() }
        for (server in db.page(Category.RESERVE, limit = 5, sort = SortOrder.CHECKED).sortedBy { it.checkedAt }.take(3)) {
            if (server.id == activeId) continue
            host.recheck(server)?.let { db.record(server.id, guard.filter(it)) }
        }
    }

    private fun stopMonitor() {
        monitorJob?.cancel(); monitorJob = null
        networkCallback?.let { runCatching { connectivity.unregisterNetworkCallback(it) } }; networkCallback = null
    }

    fun routeContext(): RouteContext = RouteContext(
        gatewaySocksPort = gateway?.takeIf { it.running }?.socksPort ?: 0, gatewayAuth = config.gateway.user.isNotEmpty(), vpnActive = vpnPresent(),
        gatewayHttpPort = gateway?.takeIf { it.running }?.httpPort ?: 0, uceVpnSocksPort = activeUceVpnPort())

    private fun activeUceVpnPort(): Int {
        val connection = connections.state.value
        return if (connection.mode == UceMode.VPN && connection.state == ConnectionState.CONNECTED)
            verifiedUceSocksPort(context) else 0
    }

    companion object {
        const val MAX_RECHECK = 100_000
        const val RELAY_PORT = 10821
        @Volatile private var instance: UceEngine? = null
        /** Уже созданный движок или null: для мест, которым не нужно открывать базу. */
        fun peek(): UceEngine? = instance

        @JvmStatic fun get(context: Context): UceEngine = instance ?: synchronized(this) {
            instance ?: UceEngine(context.applicationContext).also { instance = it }
        }
    }
}
