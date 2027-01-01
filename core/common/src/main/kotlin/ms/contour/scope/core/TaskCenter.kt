package ms.contour.scope.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Job
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import kotlin.coroutines.CoroutineContext
import kotlin.coroutines.EmptyCoroutineContext
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.Executors
import android.content.Context

/**
 * Единый реестр длительных операций приложения: проверки сайтов, обходы, сканирования, проверка потоков.
 * Экран «Задачи» и пилюля «Задачи: N» в шапке читают его вместе с живыми службами (VPN, DPI, Tor, I2P, сканер).
 * Реестр хранит активные операции и безопасную локальную историю без отменённых пользователем; подробные результаты остаются в разделах.
 */
object TaskCenter {
    enum class Kind(val title: String, val route: String, val tab: Int = 0) {
        SITE_AUDIT("Проверка сайта", "site"), CRAWL("Обход сайта", "site"), BATCH("Проверка списка сайтов", "batch"),
        SCAN("Сканирование сети", "network"), TV_CHECK("Проверка потоков", "tv"), TV_REFRESH("Обновление плейлиста", "tv"),
        TV_RECORD("Запись канала", "tv"), METRICS("Метрики поиска", "metrics"),
        UCE_SCAN("Сканер серверов", "keys", 2), KEY_SCAN("Проверка ключей", "keys", 2),
        DPI_SEARCH("Подбор DPI", "dpi"), SPEED("Скорость сети", "network", 3),
        DB_IP("База DB-IP", "ipdb"), DNS_CHECK("Проверка DNS", "smartdns"),
        RADIO("Радиообследование", "radio", 1), LAN_DISCOVERY("Обнаружение устройств", "network", 0), OTHER("Задача", "")
    }

    enum class State { RUNNING, CANCELLING, DONE, FAILED, CANCELLED, INTERRUPTED }

    data class Task(
        val id: Long,
        val kind: Kind,
        val title: String,
        val target: String,
        val state: State = State.RUNNING,
        /** От 0 до 1; отрицательное значение — ход неизвестен. */
        val progress: Float = -1f,
        val detail: String = "",
        val startedAt: Long = System.currentTimeMillis(),
        val finishedAt: Long = 0L,
        val cancellable: Boolean = false,
        val resultRef: String = ""
    ) { val active: Boolean get() = state == State.RUNNING || state == State.CANCELLING }

    private const val KEEP_FINISHED = 100
    private val ids = AtomicLong(System.currentTimeMillis()*1000)
    private val disk = Executors.newSingleThreadExecutor { r -> Thread(r,"contour-task-history").apply { isDaemon=true } }
    private var history: TaskHistoryStore? = null
    private var historyReady=false
    private var historyEpoch=0L

    @Synchronized fun initialize(context:Context) {
        if(history!=null)return
        val store=TaskHistoryStore(context.applicationContext)
        history=store
        val epoch=historyEpoch
        disk.execute {
            val restored=store.read()
            synchronized(this) {
                if(epoch==historyEpoch) {
                    _tasks.update { list -> trim((list+restored).distinctBy{it.id}.sortedByDescending{it.startedAt}) }
                    ids.updateAndGet { old -> maxOf(old, (restored.maxOfOrNull{it.id}?:0L)+1) }
                }
                historyReady=true
                persistLocked()
            }
        }
    }

    private fun persistLocked() {
        val store=history?:return
        if(!historyReady)return
        val snapshot=_tasks.value
        disk.execute { store.write(snapshot) }
    }
    private val cancels = java.util.concurrent.ConcurrentHashMap<Long, () -> Unit>()
    private val _tasks = MutableStateFlow<List<Task>>(emptyList())
    val tasks: StateFlow<List<Task>> = _tasks.asStateFlow()

    /** Регистрирует начатую операцию и возвращает её номер. [onCancel] вызывается по кнопке «Остановить». */
    @Synchronized fun start(kind: Kind, title: String, target: String = "", onCancel: (() -> Unit)? = null): Long {
        val id = ids.getAndIncrement()
        if (onCancel != null) cancels[id] = onCancel
        _tasks.update { list -> trim(listOf(Task(id, kind, title, target, cancellable = onCancel != null)) + list) }
        persistLocked()
        return id
    }

    @Synchronized fun progress(id: Long, progress: Float, detail: String = "") {
        _tasks.update { list -> list.map { if (it.id == id && it.state == State.RUNNING) it.copy(progress = progress.coerceAtMost(1f), detail = detail.ifEmpty { it.detail }) else it } }
    }

    @Synchronized fun finish(id: Long, state: State = State.DONE, detail: String = "", resultRef: String = "") {
        require(state != State.RUNNING && state != State.CANCELLING)
        cancels.remove(id)
        _tasks.update { list -> trim(list.map { if (it.id == id && it.active) it.copy(state = if (it.state == State.CANCELLING) State.CANCELLED else state, finishedAt = System.currentTimeMillis(), progress = if (state == State.DONE) 1f else it.progress, detail = detail.ifEmpty { it.detail }, cancellable = false, resultRef = if(state==State.DONE) TaskHistoryCodec.ref(resultRef) else "") else it }) }
        persistLocked()
    }

    /** Останавливает операцию через сохранённый обработчик отмены. */
    fun cancel(id: Long) {
        val action = synchronized(this) {
            val callback = cancels.remove(id) ?: return
            if (_tasks.value.none { it.id == id && it.state == State.RUNNING }) return
            _tasks.update { list -> list.map { if (it.id == id) it.copy(state = State.CANCELLING, detail = "Останавливаю…", cancellable = false) else it } }
            persistLocked()
            callback
        }
        // Do not mark finished until the exact worker acknowledges its cleanup.
        try { action() } catch (_: Exception) {
            synchronized(this) {
                _tasks.update { list -> list.map { if (it.id == id && it.state == State.CANCELLING) it.copy(detail = "Не удалось запросить остановку; ожидаю завершения операции") else it } }
            }
        }
    }

    class Handle internal constructor(val id: Long) {
        @Volatile internal var terminal = State.DONE
        @Volatile internal var resultDetail = ""
        fun progress(value: Float, detail: String = "") = TaskCenter.progress(id,value,detail)
        fun done(detail: String) { resultDetail = detail; terminal = State.DONE }
        fun failed(detail: String) { resultDetail = detail; terminal = State.FAILED }
        fun cancelled(detail: String = "Остановлено") { resultDetail = detail; terminal = State.CANCELLED }
    }

    data class Tracked(val job: Job, val id: Long) { fun cancel() = TaskCenter.cancel(id) }

    /** The job is registered before it can run and only that job receives the cancellation.
     * Terminal status is emitted after coroutine/children/finally cleanup, including pre-start cancellation. */
    fun launchTracked(scope: CoroutineScope, kind: Kind, title: String, target: String = "",
                      context: CoroutineContext = EmptyCoroutineContext, beforeCancel: (() -> Unit)? = null,
                      block: suspend CoroutineScope.(Handle) -> Unit): Tracked {
        lateinit var handle: Handle
        val job = scope.launch(context, start = CoroutineStart.LAZY) { block(handle) }
        val id = start(kind,title,target) { try { beforeCancel?.invoke() } finally { job.cancel() } }
        handle = Handle(id)
        job.invokeOnCompletion { cause ->
            val state = when (cause) {
                is CancellationException -> State.CANCELLED
                null -> handle.terminal
                else -> State.FAILED
            }
            val detail = handle.resultDetail.ifBlank { when (state) {
                State.CANCELLED -> "Остановлено"
                State.FAILED -> "Ошибка выполнения"
                else -> "Завершено"
            } }
            finish(id,state,detail)
        }
        job.start()
        return Tracked(job,id)
    }

    @Synchronized fun clearFinished() { historyEpoch++; _tasks.update { list -> list.filter { it.active } }; persistLocked() }

    private fun trim(list: List<Task>): List<Task> {
        var finished = 0
        return list.filter { if (it.state == State.CANCELLED) false else if (it.active) true else { finished++; finished <= KEEP_FINISHED } }
    }
}
