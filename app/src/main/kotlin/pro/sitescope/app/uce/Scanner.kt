package pro.sitescope.app.uce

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
import java.util.concurrent.atomic.AtomicInteger

enum class Performance(val title: String, val fetch: Int, val proxy: Int, val xray: Int, val singbox: Int) {
    GENTLE("Щадящий", 2, 8, 2, 1), BALANCED("Сбалансированный", 4, 24, 4, 2), MAXIMUM("Максимальный", 6, 48, 8, 4),
    CUSTOM("Пользовательский", 4, 24, 4, 2)
}

data class ScanLimits(val fetch: Int, val proxy: Int, val xray: Int, val singbox: Int, val queue: Int = 256, val batch: Int = 200) {
    companion object {
        fun of(p: Performance) = ScanLimits(p.fetch, p.proxy, p.xray, p.singbox)
    }
}

data class ResourceSample(val freeHeapBytes: Long, val batteryPercent: Int, val charging: Boolean, val thermalStatus: Int, val online: Boolean)

/** Доля разрешённой интенсивности: 0 — пауза до восстановления. */
object ResourceGovernor {
    fun factor(s: ResourceSample): Double = when {
        !s.online -> 0.0
        s.thermalStatus >= 4 -> 0.0
        s.freeHeapBytes < 24L * 1024 * 1024 -> 0.0
        s.thermalStatus == 3 || s.freeHeapBytes < 48L * 1024 * 1024 -> 0.25
        !s.charging && s.batteryPercent in 0..15 -> 0.25
        s.thermalStatus == 2 || s.freeHeapBytes < 96L * 1024 * 1024 || (!s.charging && s.batteryPercent in 16..30) -> 0.5
        else -> 1.0
    }
}

data class ScanProgress(
    val running: Boolean = false, val paused: Boolean = false, val stage: String = "",
    val sourcesTotal: Int = 0, val sourcesDone: Int = 0, val received: Int = 0, val added: Int = 0,
    val queued: Int = 0, val active: Int = 0, val checked: Int = 0, val working: Int = 0, val inconclusive: Int = 0,
    val engineErrors: Int = 0, val throttle: String = ""
)

data class SourceLoad(val source: Source, val status: Int, val items: Sequence<ServerRecord>, val elapsedMs: Long, val error: String)

/**
 * Конвейер «источники → разбор → дедупликация → база → проверка». Все очереди ограничены:
 * когда проверка не успевает, загрузка приостанавливается (backpressure).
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
    private val onProgress: (ScanProgress) -> Unit = {}
) {
    private val paused = MutableStateFlow(false)
    private val sourcesDone = AtomicInteger(); private val received = AtomicInteger(); private val added = AtomicInteger()
    private val queued = AtomicInteger(); private val active = AtomicInteger(); private val checked = AtomicInteger()
    private val working = AtomicInteger(); private val inconclusive = AtomicInteger(); private val engineErrors = AtomicInteger()
    val maxQueued = AtomicInteger()
    @Volatile private var total = 0
    @Volatile private var stage = ""
    @Volatile private var throttle = ""
    @Volatile private var lastPublish = 0L

    fun pause() { paused.value = true; publish(true) }
    fun resume() { paused.value = false; publish(true) }

    fun snapshot(running: Boolean = true) = ScanProgress(running, paused.value, stage, total, sourcesDone.get(), received.get(), added.get(),
        queued.get(), active.get(), checked.get(), working.get(), inconclusive.get(), engineErrors.get(), throttle)

    private fun publish(force: Boolean = false, running: Boolean = true) {
        val now = System.currentTimeMillis()
        if (force || now - lastPublish >= 400) { lastPublish = now; onProgress(snapshot(running)) }
    }

    private suspend fun gate(worker: Int, workers: Int) {
        while (true) {
            if (paused.value) paused.first { !it }
            val factor = governor()
            val allowed = if (factor <= 0.0) 0 else maxOf(1, (workers * factor).toInt())
            if (worker < allowed) { if (factor >= 1.0) throttle = ""; return }
            throttle = if (factor <= 0.0) "Пауза: нет сети, перегрев или мало памяти" else "Интенсивность снижена"
            publish()
            delay(1_000)
        }
    }

    /**
     * [sources] скачиваются, их записи сразу идут на проверку; [existing] — идентификаторы для перепроверки.
     * [verify] = false только собирает базу.
     */
    suspend fun run(sources: List<Source>, existing: LongArray = LongArray(0), protocols: Set<Protocol> = emptySet(), verify: Boolean = true, maxPerSource: Int = 20_000) {
        total = sources.size; stage = if (sources.isEmpty()) "Проверка" else "Сбор и проверка"
        publish(true)
        try {
            coroutineScope {
                val queues = Engine.entries.associateWith { Channel<Long>(limits.queue) }
                val workers = Engine.entries.flatMap { engine ->
                    val count = when (engine) { Engine.NATIVE -> limits.proxy; Engine.XRAY -> limits.xray; Engine.SINGBOX -> limits.singbox }
                    List(count) { index -> launch { work(queues.getValue(engine), index, count, engine) } }
                }
                suspend fun offer(id: Long, engine: Engine) {
                    val size = queued.incrementAndGet()
                    maxQueued.updateAndGet { maxOf(it, size) }
                    queues.getValue(engine).send(id)
                }
                val producers = ArrayList<kotlinx.coroutines.Job>()
                val fetchGate = Semaphore(limits.fetch)
                for (source in sources) producers += launch {
                    fetchGate.withPermit {
                        if (paused.value) paused.first { !it }
                        val result = try { load(source) } catch (e: CancellationException) { throw e }
                            catch (e: Exception) { SourceLoad(source, 0, emptySequence(), 0, e.javaClass.simpleName) }
                        var got = 0; var fresh = 0
                        for (chunk in result.items.take(maxPerSource).filter { protocols.isEmpty() || it.protocol in protocols }.chunked(limits.batch)) {
                            got += chunk.size; received.addAndGet(chunk.size)
                            val ids = store(chunk)
                            fresh += ids.size; added.addAndGet(ids.size)
                            publish()
                            if (verify) for (id in ids) byId(id)?.let { offer(id, it.engine) }
                        }
                        val ok = result.error.isEmpty() && got > 0
                        sourceDone(source.copy(
                            fetchedAt = System.currentTimeMillis(), httpStatus = result.status, received = got, unique = fresh,
                            averageLoadMs = if (source.averageLoadMs == 0L) result.elapsedMs else (source.averageLoadMs * 3 + result.elapsedMs) / 4,
                            errors = if (ok) 0 else source.errors + 1,
                            lastError = if (ok) "" else result.error.ifEmpty { "Не получено ни одной записи" }))
                        sourcesDone.incrementAndGet(); publish(true)
                    }
                }
                producers += launch {
                    for (id in existing) { val server = byId(id) ?: continue; offer(id, server.engine) }
                }
                producers.joinAll()
                stage = "Проверка очереди"
                queues.values.forEach { it.close() }
                workers.joinAll()
            }
            stage = "Готово"
        } finally {
            queued.set(0); active.set(0)
            publish(true, running = false)
        }
    }

    private suspend fun work(queue: Channel<Long>, index: Int, count: Int, engine: Engine) {
        for (id in queue) {
            gate(index, count)
            queued.decrementAndGet()
            val server = byId(id) ?: continue
            if (server.blocked) continue
            active.incrementAndGet()
            try {
                val result = try {
                    withTimeoutOrNull(90_000) { validator(engine).check(server) }
                        ?: CheckResult(Outcome.INCONCLUSIVE, reason = "Превышено общее время проверки")
                } catch (e: CancellationException) { throw e }
                catch (e: Exception) {
                    if (engine != Engine.NATIVE) engineErrors.incrementAndGet()
                    CheckResult(Outcome.INCONCLUSIVE, reason = "Ошибка проверки: " + e.javaClass.simpleName)
                }
                val stored = record(server, result)
                checked.incrementAndGet()
                if (stored?.status?.working == true && result.outcome == Outcome.SUCCESS) working.incrementAndGet()
                if (result.outcome == Outcome.INCONCLUSIVE) inconclusive.incrementAndGet()
            } finally { active.decrementAndGet(); publish() }
        }
    }
}
