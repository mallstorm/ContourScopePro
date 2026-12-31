package ms.contour.scope.site

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.AuditEngine
import ms.contour.scope.CrawlerEngine
import ms.contour.scope.DataStore
import ms.contour.scope.Models
import ms.contour.scope.SearchMetricsEngine
import ms.contour.scope.storage.SecureStore
import ms.contour.scope.core.TaskCenter

class SiteHistoryItem(val target: String, val host: String, val score: Int, val time: Long, val full: Boolean)

class SiteViewModel(app: Application) : AndroidViewModel(app) {
    var input by mutableStateOf("")
    var fullCrawl by mutableStateOf(false)
    var maxPages by mutableStateOf(25)
    var running by mutableStateOf(false)
    var stage by mutableStateOf("")
    var stageDetail by mutableStateOf("")
    var report by mutableStateOf<Report?>(null)
    var archived by mutableStateOf(false); private set
    private var resultRef = ""
    var history by mutableStateOf(listOf<SiteHistoryItem>())
    var monitored by mutableStateOf(setOf<String>())
    var watchChanges by mutableStateOf(false)
    /** Скорость по Google PageSpeed (мобильная): подгружается после отчёта, чтобы не задерживать оценку. */
    var psi by mutableStateOf<SearchMetricsEngine.PageSpeed?>(null)
    var psiLoading by mutableStateOf(false)
    private var psiFor = ""
    private var psiJob: Job? = null
    private val psiGate = SiteOperationGate()
    private val auditGate = SiteOperationGate()
    private var historyRequest = 0L

    private fun clearSpeed() {
        psiGate.invalidate()
        psiJob?.cancel()
        psi = null; psiLoading = false; psiFor = ""
    }

    fun loadSpeed(r: Report, force: Boolean = false) {
        if (report !== r || archived) return
        val key = r.target + "@" + r.timestamp
        if (!force && psiFor == key) return
        clearSpeed()
        val ticket = psiGate.begin(key)
        val exactRef=resultRef
        val measuredAt=System.currentTimeMillis()
        psiFor = key; psiLoading = true
        psiJob = viewModelScope.launch {
            val p = withContext(Dispatchers.IO) {
                val apiKey = try { SecureStore(getApplication<Application>()).get("pagespeed_key") ?: "" } catch (_: Exception) { "" }
                try { SearchMetricsEngine.pageSpeed(SearchMetricsEngine.normalizeUrl(r.target), "mobile", apiKey) }
                catch (e: CancellationException) { throw e } catch (_: Exception) { null }
            }
            if (report === r && psiGate.finish(ticket)) {
                psi = p; psiLoading = false
                if(p!=null && exactRef.isNotBlank()) viewModelScope.launch(Dispatchers.IO) {
                    SiteReportArchive.updateSpeed(getApplication<Application>(),exactRef,r.timestamp,p,measuredAt)
                }
            }
        }
    }

    init { refreshHistory(); monitored = SiteMonitor.targets(app) }

    fun refreshHistory() {
        val request = ++historyRequest
        viewModelScope.launch(Dispatchers.IO) {
            val list = try {
                val seen = HashSet<String>()
                DataStore(getApplication<Application>()).audits().filter { it.host.isNotEmpty() && seen.add(it.host + it.fullCrawl) }.take(30)
                    .map { SiteHistoryItem(it.target, it.host, it.score, it.timestamp, it.fullCrawl) }
            } catch (e: Exception) { emptyList() }
            withContext(Dispatchers.Main) { if (historyRequest == request) history = list }
        }
    }

    fun run(target: String = input) {
        val text = target.trim()
        if (text.isEmpty() || running) return
        clearSpeed();archived=false;resultRef=""
        input = text; running = true; report = null
        stage = "Открываем сайт"; stageDetail = SiteExtras.normalize(text)
        val full = fullCrawl; val pages = maxPages
        val operation = auditGate.begin(text)
        val task = TaskCenter.start(if (full) TaskCenter.Kind.CRAWL else TaskCenter.Kind.SITE_AUDIT, if (full) "Обход сайта" else "Проверка сайта", text) { requestCancel(operation) }
        operation.taskId = task
        viewModelScope.launch {
            var result: Report? = null
            var savedRef=""
            try {
                result = withContext(Dispatchers.IO) {
                    val store = DataStore(getApplication<Application>())
                    val audit: Models.AuditResult = if (full) {
                        post(operation, "Обходим страницы", "")
                        val config = CrawlerEngine.Config().apply { maxPages = pages }
                        CrawlerEngine.crawl(text, config, object : CrawlerEngine.ProgressListener {
                            override fun onProgress(crawled: Int, maxPages: Int, discovered: Int, currentUrl: String?) {
                                post(operation, "Обходим страницы: $crawled из $maxPages", currentUrl ?: "")
                            }
                            override fun isCancelled(): Boolean = operation.cancelled
                        })
                    } else {
                        post(operation,"Проверяем страницу, домен и почту", "HTTP · DNS · сертификат · технологии")
                        AuditEngine.run(text)
                    }
                    if (operation.cancelled) null else {
                        post(operation,"Замеряем скорость и защиту", "Цепочка переходов · заголовки · ссылки")
                        val extras = SiteExtras.collect(text, checkLinks = true, maxLinks = 30) { operation.cancelled }
                        if (operation.cancelled) return@withContext null
                        val previous = try { store.audits().firstOrNull { it.host == audit.host && it.timestamp < audit.timestamp }?.score } catch (_: Exception) { null }
                        val built = SiteReportBuilder.build(audit, extras, previous)
                        audit.score = built.score
                        if (!auditGate.current(operation) || !operation.claimSave()) return@withContext null
                        try { store.saveAudit(audit) } catch (_: Exception) {}
                        if(!operation.cancelled) {
                            val ref="site:$task"
                            if(SiteReportArchive.save(getApplication<Application>(),ref,SiteReportArchive.Snapshot(built,full))) savedRef=ref
                        }
                        built.takeUnless { operation.cancelled }
                    }
                }
            } catch (e: CancellationException) {
                auditGate.cancel(operation)
                throw e
            } catch (_: Exception) { /* Exact task is failed below. */ }
            finally {
                val current = auditGate.finish(operation)
                val state = when {
                    operation.cancelled -> TaskCenter.State.CANCELLED
                    result != null && current -> TaskCenter.State.DONE
                    else -> TaskCenter.State.FAILED
                }
                TaskCenter.finish(task, state, when (state) {
                    TaskCenter.State.CANCELLED -> "Остановлено"
                    TaskCenter.State.DONE -> "Оценка ${result?.score}"
                    else -> "Не удалось выполнить проверку"
                },resultRef=savedRef)
                if (current) { running = false; if (!operation.cancelled) { resultRef=savedRef;report = result; refreshHistory() } }
            }
        }
    }

    private fun post(operation: SiteOperationGate.Ticket, title: String, detail: String) {
        if (!auditGate.current(operation)) return
        TaskCenter.progress(operation.taskId, -1f, title)
        viewModelScope.launch(Dispatchers.Main.immediate) {
            if (auditGate.current(operation)) { stage = title; stageDetail = detail }
        }
    }

    private fun requestCancel(operation: SiteOperationGate.Ticket) {
        val wasCurrent = auditGate.current(operation)
        auditGate.cancel(operation)
        viewModelScope.launch(Dispatchers.Main.immediate) {
            if (wasCurrent && auditGate.ticket() == null) { running = false; stage = ""; stageDetail = "" }
        }
    }

    fun cancel() { auditGate.ticket()?.let { TaskCenter.cancel(it.taskId) } }
    suspend fun openArchived(ref:String):Boolean {
        if(running)return false
        val snapshot=withContext(Dispatchers.IO){SiteReportArchive.load(getApplication<Application>(),ref)}?:return false
        if(running)return false
        clearSpeed();archived=true;resultRef=ref
        fullCrawl=snapshot.full;input=snapshot.report.target;report=snapshot.report;psi=snapshot.speed
        return true
    }
    fun clear() { clearSpeed(); report = null;archived=false;resultRef="" }
    override fun onCleared() {
        clearSpeed(); auditGate.invalidate()
        super.onCleared()
    }

    fun toggleMonitor(target: String) {
        monitored = SiteMonitor.toggle(getApplication<Application>(), target)
        watchChanges = SiteMonitor.watchesChanges(getApplication<Application>(), target)
    }

    fun loadWatchChanges(target: String) { watchChanges = SiteMonitor.watchesChanges(getApplication<Application>(), target) }

    fun toggleWatchChanges(target: String) {
        watchChanges = !watchChanges
        SiteMonitor.setWatchesChanges(getApplication<Application>(), target, watchChanges)
    }
}
