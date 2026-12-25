package ms.contour.scope.uce

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.joinAll
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.yield
import java.util.concurrent.atomic.AtomicInteger

enum class Performance(val title: String, val fetch: Int, val proxy: Int, val xray: Int, val singbox: Int, val tcp: Int) {
    GENTLE("Щадящий", 2, 8, 2, 1, 16), BALANCED("Сбалансированный", 4, 24, 4, 2, 32), MAXIMUM("Максимальный", 6, 48, 8, 4, 64),
    CUSTOM("Пользовательский", 4, 24, 4, 2, 32)
}

data class ScanLimits(val fetch: Int, val proxy: Int, val xray: Int, val singbox: Int, val queue: Int = 256, val batch: Int = 200, val tcp: Int = 32, val dns: Int = 32) {
    companion object {
        fun of(p: Performance) = ScanLimits(p.fetch, p.proxy, p.xray, p.singbox, tcp = p.tcp)
    }
}

data class ResourceSample(
    val freeHeapBytes: Long, val batteryPercent: Int, val charging: Boolean, val thermalStatus: Int, val online: Boolean,
    /** Открытые файловые дескрипторы процесса, включая сокеты. */
    val openFiles: Int = 0,
    /** Доля времени всех ядер, занятая процессом приложения, 0..1. */
    val cpuLoad: Double = 0.0
)

/** Доля разрешённой интенсивности: 0 — пауза до восстановления. */
object ResourceGovernor {
    fun factor(s: ResourceSample): Double = when {
        !s.online -> 0.0
        s.thermalStatus >= 4 -> 0.0
        s.freeHeapBytes < 24L * 1024 * 1024 -> 0.0
        s.thermalStatus == 3 || s.freeHeapBytes < 48L * 1024 * 1024 || s.openFiles > 900 -> 0.25
        !s.charging && s.batteryPercent in 0..15 -> 0.25
        s.thermalStatus == 2 || s.freeHeapBytes < 96L * 1024 * 1024 || s.openFiles > 600 || s.cpuLoad > 0.8 || (!s.charging && s.batteryPercent in 16..30) -> 0.5
        else -> 1.0
    }
}

data class ScanProgress(
    val running: Boolean = false, val paused: Boolean = false, val stage: String = "",
    val sourcesTotal: Int = 0, val sourcesDone: Int = 0, val received: Int = 0, val added: Int = 0,
    val queued: Int = 0, val active: Int = 0, val checked: Int = 0, val working: Int = 0, val inconclusive: Int = 0,
    val engineErrors: Int = 0, val throttle: String = "",
    /** Сколько серверов всего поставлено в план проверки; растёт, пока загружаются источники. */
    val planned: Int = 0, val loading: Boolean = false, val startedAt: Long = 0, val skipped: Int = 0
) {
    val completed: Int get() = checked + skipped
    val remaining: Int get() = (planned - completed).coerceAtLeast(0)
    /** Грубый прогноз по средней скорости; null, пока данных мало или план ещё растёт. */
    fun minutesLeft(now: Long): Long? {
        if (!running || paused || loading || checked < 50 || startedAt == 0L || remaining == 0) return null
        return ((now - startedAt) * remaining / checked + 59_999) / 60_000
    }
}

/** Общий изменяемый предел полных HTTP/SOCKS-проверок, включая два разных канала. */
internal class AdaptiveProxyPermits(private val maximum: Int) {
    private val inUse = AtomicInteger()
    private val changed = MutableStateFlow(0)
    private fun tryAcquire(factor: Double): Boolean {
        val allowed = if (factor <= 0.0) 0 else maxOf(1, (maximum * factor).toInt()).coerceAtMost(maximum)
        while (true) {
            val current = inUse.get()
            if (current >= allowed) return false
            if (inUse.compareAndSet(current, current + 1)) return true
        }
    }

    suspend fun acquire(factor: () -> Double) {
        while (true) {
            val observed = changed.value
            if (tryAcquire(factor())) return
            // Освобождение будит ожидающих; таймер учитывает изменение нагрузки без освобождения.
            withTimeoutOrNull(250) { changed.first { it != observed } }
        }
    }

    fun release() {
        inUse.decrementAndGet()
        synchronized(changed) { changed.value = changed.value + 1 }
    }
}

/** Идентификаторы, ожидающие проверки. Группы (источники) выдаются по очереди, чтобы ни одна не ждала конца другой. */
class RoundRobinIds {
    private val groups = LinkedHashMap<String, ArrayDeque<Long>>()
    @Synchronized fun add(group: String, ids: List<Long>) { if (ids.isNotEmpty()) groups.getOrPut(group) { ArrayDeque() }.addAll(ids) }
    @Synchronized fun next(): Long? {
        val key = groups.keys.firstOrNull() ?: return null
        val queue = groups.remove(key)!!
        val id = queue.removeFirst()
        if (queue.isNotEmpty()) groups[key] = queue
        return id
    }
}

data class SourceLoad(val source: Source, val status: Int, val items: Sequence<ServerRecord>, val elapsedMs: Long, val error: String,
    val etag: String = "", val lastModified: String = "", val importKey: String = "", val inconclusive: Boolean = false)

/**
 * Конвейер «источники → разбор → дедупликация → база» и независимая от него проверка.
 * Источники не ждут проверки: в памяти остаются только идентификаторы, а очереди обработчиков ограничены.
 */
class Scanner(
    private val limits: ScanLimits,
    private val load: suspend (Source) -> SourceLoad,
    private val store: (List<ServerRecord>) -> List<Long>,
    private val byId: (Long) -> ServerRecord?,
    private val validator: (Engine) -> ServerValidator,
    private val record: (ServerRecord, CheckResult) -> ServerRecord?,
    private val sourceDone: (Source) -> Unit,
    private val governor: () -> Double = { 1.0 },
    private val onProgress: (ScanProgress) -> Unit = {},
    private val networkStamp: () -> String = { "" },
    private val filterResult: (CheckResult) -> CheckResult = { it }
) {
    private val paused = MutableStateFlow(false)
    private val sourcesDone = AtomicInteger(); private val received = AtomicInteger(); private val added = AtomicInteger()
    private val planned = AtomicInteger(); private val skipped = AtomicInteger()
    private val active = AtomicInteger(); private val checked = AtomicInteger()
    private val working = AtomicInteger(); private val inconclusive = AtomicInteger(); private val engineErrors = AtomicInteger()
    private val waiting = java.util.concurrent.ConcurrentHashMap.newKeySet<Long>()
    private val inWork = java.util.concurrent.ConcurrentHashMap.newKeySet<Long>()
    /** Временное состояние сервера во время сканирования; в базу не пишется, чтобы не застрять после сбоя. */
    fun activity(id: Long): ServerStatus? = if (id in inWork) ServerStatus.CHECKING else if (id in waiting) ServerStatus.QUEUED else null

    /** Наибольшее заполнение ограниченной очереди обработчиков. */
    val maxQueued = AtomicInteger()
    private val startedAt = System.currentTimeMillis()
    @Volatile private var total = 0
    @Volatile private var stage = ""
    @Volatile private var throttle = ""
    @Volatile private var lastPublish = 0L

    fun pause() { paused.value = true; publish(true) }
    fun resume() { paused.value = false; publish(true) }

    fun snapshot(running: Boolean = true): ScanProgress {
        val done = checked.get(); val omitted = skipped.get(); val plan = planned.get()
        val current = if (running) active.get() else 0
        return ScanProgress(running, paused.value, stage, total, sourcesDone.get(), received.get(), added.get(),
            if (running) (plan - done - omitted - current).coerceAtLeast(0) else 0,
            current, done, working.get(), inconclusive.get(), engineErrors.get(), throttle,
            plan, running && sourcesDone.get() < total, startedAt, omitted)
    }

    private fun publish(force: Boolean = false, running: Boolean = true) {
        val now = System.currentTimeMillis()
        if (force || now - lastPublish >= 400) { lastPublish = now; onProgress(snapshot(running)) }
    }

    /** Ждёт разрешения взять следующее задание. Если заданий больше не будет, не удерживает обработчик. */
    private suspend fun gate(worker: Int, workers: Int, drained: () -> Boolean) {
        while (!drained()) {
            if (paused.value) paused.first { !it }
            val factor = governor()
            val allowed = if (factor <= 0.0) 0 else maxOf(1, (workers * factor).toInt())
            if (worker < allowed) { if (factor >= 1.0) throttle = ""; return }
            throttle = if (factor <= 0.0) "Пауза: нет сети, перегрев или мало памяти" else "Интенсивность снижена"
            publish()
            delay(1_000)
        }
    }

    private class Lane(capacity: Int) {
        val pending = RoundRobinIds()
        val queue = Channel<Long>(capacity)
        val wake = Channel<Unit>(Channel.CONFLATED)
        val inQueue = AtomicInteger()
        @Volatile var fed = false
    }

    /**
     * [sources] скачиваются целиком, не дожидаясь проверки; [existing] — идентификаторы из базы
     * (в том числе оставшиеся непроверенными после прошлой остановки). [verify] = false только собирает базу.
     */
    suspend fun run(sources: List<Source>, existing: LongArray = LongArray(0), protocols: Set<Protocol> = emptySet(), verify: Boolean = true, maxPerSource: Int = DEFAULT_SOURCE_LIMIT) {
        total = sources.size
        stage = if (sources.isEmpty()) "Проверка" else if (verify) "Загрузка и проверка" else "Загрузка источников"
        publish(true)
        try {
            coroutineScope {
                val lanes = Engine.entries.associateWith { Lane(limits.queue) }
                val producing = java.util.concurrent.atomic.AtomicBoolean(true)
                fun plan(group: String, ids: List<Long>) {
                    for ((engine, list) in ids.mapNotNull { id -> byId(id)?.let { it.engine to id } }.groupBy({ it.first }, { it.second })) {
                        planned.addAndGet(list.size)
                        waiting.addAll(list)
                        val lane = lanes.getValue(engine)
                        lane.pending.add(group, list); lane.wake.trySend(Unit)
                    }
                }
                val feeders = lanes.values.map { lane ->
                    launch {
                        while (true) {
                            val finished = !producing.get()
                            val id = lane.pending.next()
                            if (id != null) {
                                maxQueued.updateAndGet { maxOf(it, lane.inQueue.incrementAndGet()) }
                                lane.queue.send(id)
                            } else if (finished) break
                            else lane.wake.receive()
                        }
                        lane.fed = true; lane.queue.close()
                    }
                }
                // Классические прокси проходят очереди DNS → TCP → отдельно HTTP и SOCKS.
                val resolved = Lane(limits.queue)
                val resolvers = List(limits.dns) { index -> launch {
                    sift(lanes.getValue(Engine.NATIVE), { resolved }, index, limits.dns) { validator(Engine.NATIVE).resolve(it) }
                } }
                val resolveEnd = launch { resolvers.joinAll(); resolved.fed = true; resolved.queue.close() }
                val http = Lane(limits.queue); val socks = Lane(limits.queue)
                val sieve = List(limits.tcp) { index -> launch {
                    sift(resolved, { if (it.protocol == Protocol.HTTP || it.protocol == Protocol.HTTPS) http else socks }, index, limits.tcp) {
                        validator(Engine.NATIVE).precheck(it)
                    }
                } }
                val sieveEnd = launch { sieve.joinAll(); for (lane in listOf(http, socks)) { lane.fed = true; lane.queue.close() } }
                // Предел одновременных полных проверок прокси общий для HTTP и SOCKS.
                val proxyPermits = AdaptiveProxyPermits(limits.proxy)
                val workers = listOf(http, socks).flatMap { lane ->
                    List(limits.proxy) { index -> launch { work(lane, index, limits.proxy, Engine.NATIVE, true, proxyPermits) } }
                } + listOf(Engine.XRAY to limits.xray, Engine.SINGBOX to limits.singbox).flatMap { (engine, count) ->
                    List(count) { index -> launch { work(lanes.getValue(engine), index, count, engine, false, null) } }
                }
                val producers = ArrayList<kotlinx.coroutines.Job>()
                val fetchGate = Semaphore(limits.fetch)
                for (source in sources) producers += launch {
                    fetchGate.withPermit {
                        if (paused.value) paused.first { !it }
                        val result = try { load(source) } catch (e: CancellationException) { throw e }
                            catch (e: Exception) { SourceLoad(source, 0, emptySequence(), 0, e.javaClass.simpleName) }
                        if (result.inconclusive) {
                            sourcesDone.incrementAndGet(); publish(true)
                            return@withPermit
                        }
                        val expectedKey = SourceImportCache.key(source, protocols, maxPerSource)
                        if (result.status == 304 && result.error.isEmpty() && result.importKey == expectedKey && SourceImportCache.usable(source, expectedKey)) {
                            sourceDone(source.copy(fetchedAt = System.currentTimeMillis(), httpStatus = 304,
                                averageLoadMs = if (source.averageLoadMs == 0L) result.elapsedMs else (source.averageLoadMs * 3 + result.elapsedMs) / 4,
                                errors = 0, lastError = "", etag = result.etag.ifEmpty { source.etag },
                                lastModified = result.lastModified.ifEmpty { source.lastModified }))
                            sourcesDone.incrementAndGet(); publish(true)
                            return@withPermit
                        }
                        var got = 0; var fresh = 0
                        for (chunk in result.items.filter { protocols.isEmpty() || it.protocol in protocols }.take(maxPerSource).chunked(limits.batch)) {
                            got += chunk.size; received.addAndGet(chunk.size)
                            val ids = store(chunk)
                            fresh += ids.size; added.addAndGet(ids.size)
                            if (verify) plan(source.id, ids)
                            publish()
                            yield()
                        }
                        val ok = result.error.isEmpty() && got > 0
                        sourceDone(source.copy(
                            fetchedAt = System.currentTimeMillis(), httpStatus = result.status, received = got, unique = fresh,
                            averageLoadMs = if (source.averageLoadMs == 0L) result.elapsedMs else (source.averageLoadMs * 3 + result.elapsedMs) / 4,
                            errors = if (ok) 0 else source.errors + 1,
                            lastError = if (ok) "" else result.error.ifEmpty { "Не получено ни одной записи" },
                            etag = if (ok && result.importKey == expectedKey) result.etag else "",
                            lastModified = if (ok && result.importKey == expectedKey) result.lastModified else "",
                            importKey = if (ok && result.importKey == expectedKey) result.importKey else ""))
                        sourcesDone.incrementAndGet(); publish(true)
                    }
                }
                if (existing.isNotEmpty()) producers += launch {
                    for (chunk in existing.asList().chunked(limits.batch)) { plan("backlog", chunk); publish(); yield() }
                }
                producers.joinAll()
                producing.set(false)
                lanes.values.forEach { it.wake.trySend(Unit) }
                stage = "Проверка очереди"; publish(true)
                feeders.joinAll()
                resolveEnd.join()
                sieveEnd.join()
                workers.joinAll()
            }
            stage = "Готово"
        } catch (e: CancellationException) {
            stage = "Остановлено"
            throw e
        } finally {
            active.set(0); waiting.clear(); inWork.clear()
            publish(true, running = false)
        }
    }

    /** Ступень отсева: отказ учитывается сразу, прошедшие идут в очередь [route]. */
    private suspend fun sift(input: Lane, route: (ServerRecord) -> Lane, index: Int, count: Int,
                             step: suspend (ServerRecord) -> CheckResult?) {
        while (true) {
            gate(index, count) { input.fed && input.inQueue.get() == 0 }
            val id = input.queue.receiveCatching().getOrNull() ?: break
            input.inQueue.decrementAndGet()
            val server = byId(id)
            if (server == null || server.blocked) { skipped.incrementAndGet(); waiting.remove(id); publish(); continue }
            active.incrementAndGet(); inWork += id
            var passed = false
            try {
                val refused = guarded(Engine.NATIVE) { step(server) }
                if (refused == null) passed = true else account(server, refused)
            } finally { active.decrementAndGet(); inWork -= id; if (!passed) waiting.remove(id); publish() }
            if (passed) {
                val output = route(server)
                output.inQueue.incrementAndGet()
                output.queue.send(id)
            }
        }
    }

    private suspend fun work(lane: Lane, index: Int, count: Int, engine: Engine, prechecked: Boolean, permits: AdaptiveProxyPermits?) {
        while (true) {
            gate(index, count) { lane.fed && lane.inQueue.get() == 0 }
            val id = lane.queue.receiveCatching().getOrNull() ?: break
            lane.inQueue.decrementAndGet()
            val server = byId(id)
            if (server == null || server.blocked) { skipped.incrementAndGet(); waiting.remove(id); publish(); continue }
            permits?.acquire { if (paused.value) 0.0 else governor() }
            active.incrementAndGet(); inWork += id
            try {
                val result = guarded(engine) { if (prechecked) validator(engine).checkPrechecked(server) else validator(engine).check(server) }
                account(server, result ?: CheckResult(Outcome.INCONCLUSIVE, reason = "Превышено общее время проверки"))
            } finally { active.decrementAndGet(); inWork -= id; waiting.remove(id); permits?.release(); publish() }
        }
    }

    /** Ограничивает шаг по времени и превращает сбой проверяющего в неопределённый результат. */
    private suspend fun guarded(engine: Engine, step: suspend () -> CheckResult?): CheckResult? = try {
        val before = networkStamp()
        var finished = false; var value: CheckResult? = null
        withTimeoutOrNull(90_000) { value = step(); finished = true }
        if (before != networkStamp() && value?.quarantine != true)
            CheckResult(Outcome.INCONCLUSIVE, reason = "Сеть изменилась во время проверки")
        else if (finished) value else CheckResult(Outcome.INCONCLUSIVE, reason = "Превышено общее время проверки")
    } catch (e: CancellationException) { throw e }
    catch (e: Exception) {
        if (engine != Engine.NATIVE) engineErrors.incrementAndGet()
        CheckResult(Outcome.INCONCLUSIVE, reason = "Ошибка проверки: " + e.javaClass.simpleName)
    }

    private fun account(server: ServerRecord, result: CheckResult) {
        val effective = filterResult(result)
        val stored = record(server, effective)
        checked.incrementAndGet()
        if (stored?.status?.working == true && effective.outcome == Outcome.SUCCESS) working.incrementAndGet()
        if (effective.outcome == Outcome.INCONCLUSIVE) inconclusive.incrementAndGet()
    }
    companion object { const val DEFAULT_SOURCE_LIMIT = 20_000 }

}
