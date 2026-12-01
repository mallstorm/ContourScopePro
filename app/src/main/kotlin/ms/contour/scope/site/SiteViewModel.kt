package ms.contour.scope.site

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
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
    var history by mutableStateOf(listOf<SiteHistoryItem>())
    var monitored by mutableStateOf(setOf<String>())
    var watchChanges by mutableStateOf(false)
    /** Скорость по Google PageSpeed (мобильная): подгружается после отчёта, чтобы не задерживать оценку. */
    var psi by mutableStateOf<SearchMetricsEngine.PageSpeed?>(null)
    var psiLoading by mutableStateOf(false)
    private var psiFor = ""

    fun loadSpeed(r: Report, force: Boolean = false) {
        val key = r.target + "@" + r.timestamp
        if (psiLoading || (!force && psiFor == key)) return
        psiFor = key; psi = null; psiLoading = true
        viewModelScope.launch(Dispatchers.IO) {
            val apiKey = try { SecureStore(getApplication<Application>()).get("pagespeed_key") ?: "" } catch (e: Exception) { "" }
            val p = try { SearchMetricsEngine.pageSpeed(SearchMetricsEngine.normalizeUrl(r.target), "mobile", apiKey) } catch (e: Throwable) { null }
            withContext(Dispatchers.Main) { psi = p; psiLoading = false }
        }
    }

    @Volatile private var cancelled = false
    private var job: Job? = null
    @Volatile private var taskId = 0L

    init { refreshHistory(); monitored = SiteMonitor.targets(app) }

    fun refreshHistory() {
        viewModelScope.launch(Dispatchers.IO) {
            val list = try {
                val seen = HashSet<String>()
                DataStore(getApplication<Application>()).audits().filter { it.host.isNotEmpty() && seen.add(it.host + it.fullCrawl) }.take(30)
                    .map { SiteHistoryItem(it.target, it.host, it.score, it.timestamp, it.fullCrawl) }
            } catch (e: Exception) { emptyList() }
            withContext(Dispatchers.Main) { history = list }
        }
    }

    fun run(target: String = input) {
        val text = target.trim()
        if (text.isEmpty() || running) return
        input = text; running = true; cancelled = false; report = null
        stage = "Открываем сайт"; stageDetail = SiteExtras.normalize(text)
        val full = fullCrawl; val pages = maxPages
        taskId = TaskCenter.start(if (full) TaskCenter.Kind.CRAWL else TaskCenter.Kind.SITE_AUDIT, if (full) "Обход сайта" else "Проверка сайта", text) { cancel() }
        val myTask = taskId
        job = viewModelScope.launch(Dispatchers.IO) {
            val result = try {
                val store = DataStore(getApplication<Application>())
                val audit: Models.AuditResult = if (full) {
                    post("Обходим страницы", "")
                    val config = CrawlerEngine.Config().apply { maxPages = pages }
                    CrawlerEngine.crawl(text, config, object : CrawlerEngine.ProgressListener {
                        override fun onProgress(crawled: Int, maxPages: Int, discovered: Int, currentUrl: String?) {
                            post("Обходим страницы: $crawled из $maxPages", currentUrl ?: "")
                        }
                        override fun isCancelled(): Boolean = cancelled
                    })
                } else {
                    post("Проверяем страницу, домен и почту", "HTTP · DNS · сертификат · технологии")
                    AuditEngine.run(text)
                }
                if (cancelled) null else {
                    post("Замеряем скорость и защиту", "Цепочка переходов · заголовки · ссылки")
                    val extras = SiteExtras.collect(text, checkLinks = true, maxLinks = 30) { cancelled }
                    val previous = try { store.audits().firstOrNull { it.host == audit.host && it.timestamp < audit.timestamp }?.score } catch (e: Exception) { null }
                    val built = SiteReportBuilder.build(audit, extras, previous)
                    audit.score = built.score
                    try { store.saveAudit(audit) } catch (e: Exception) { }
                    built
                }
            } catch (e: Throwable) { null }
            withContext(Dispatchers.Main) {
                running = false
                if (!cancelled) {
                    report = result; refreshHistory()
                    if (result != null) TaskCenter.finish(myTask, TaskCenter.State.DONE, "Оценка ${result.score}") else TaskCenter.finish(myTask, TaskCenter.State.FAILED, "Не удалось выполнить проверку")
                }
            }
        }
    }

    private fun post(title: String, detail: String) { stage = title; stageDetail = detail; TaskCenter.progress(taskId, -1f, title) }

    fun cancel() { cancelled = true; running = false; job?.cancel(); TaskCenter.finish(taskId, TaskCenter.State.CANCELLED, "Остановлено") }
    fun clear() { report = null }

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
