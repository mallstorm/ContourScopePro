package ms.contour.scope.dpi

import android.app.Application
import ms.contour.scope.core.TaskCenter
import kotlinx.coroutines.flow.collect
import android.content.Intent
import android.content.pm.PackageManager
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.Executors

class AppRow(val pkg: String, val label: String, val system: Boolean)

class DpiViewModel(private val app: Application) : AndroidViewModel(app) {
    var cfg by mutableStateOf(DpiStore.load(app)); private set
    var note by mutableStateOf("")
    var groups by mutableStateOf(loadGroups()); private set
    private fun loadGroups(): Set<String> {
        val p = app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE)
        val saved = p.getString("groups", null)?.split(',')?.filter { id -> DpiSites.groups.any { it.id == id } }?.toSet()
        return saved ?: setOf("youtube")
    }
    fun toggleGroup(id: String) {
        if (searching) return
        groups = if (id in groups) groups - id else groups + id
        app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).edit().putString("groups", groups.joinToString(",")).apply()
    }
    var custom by mutableStateOf("")
    var parallel by mutableStateOf(DpiSearchConcurrency.workers(
        app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).getInt("parallel_workers", DpiSearchConcurrency.MAX_WORKERS)).toFloat()); private set
    fun changeParallel(value: Float) {
        if (searching) return
        parallel = DpiSearchConcurrency.workers(kotlin.math.round(value).toInt()).toFloat()
        app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).edit().putInt("parallel_workers",parallel.toInt()).apply()
    }
    var timeout by mutableStateOf(7f)
    var fullList by mutableStateOf(false)
    private val strategyPrefs = app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE)
    var ownStrategies by mutableStateOf(strategyPrefs.getBoolean("own_strategies", false)); private set
    var strategyDraft by mutableStateOf(strategyPrefs.getString("strategy_draft", "").orEmpty()); private set
    fun chooseOwnStrategies() {
        if (searching) return
        ownStrategies = true; strategyPrefs.edit().putBoolean("own_strategies", true).apply()
    }
    fun chooseBuiltIn(full: Boolean) {
        if (searching) return
        ownStrategies = false; fullList = full; strategyPrefs.edit().putBoolean("own_strategies", false).apply()
    }
    fun changeStrategyDraft(text: String) {
        if (!searching && text.length <= DpiStrategyImport.MAX_BYTES) {
            strategyDraft = text
            strategyPrefs.edit().putString("strategy_draft", text).apply()
        }
    }
    fun importStrategies(uri: android.net.Uri) {
        if (searching) return
        viewModelScope.launch {
            try {
                val text = withContext(Dispatchers.IO) {
                    app.contentResolver.openInputStream(uri)?.use { src ->
                        val out = java.io.ByteArrayOutputStream()
                        val buffer = ByteArray(4096)
                        while (true) {
                            val count = src.read(buffer)
                            if (count < 0) break
                            require(out.size() + count <= DpiStrategyImport.MAX_BYTES) { "Файл больше 128 КиБ" }
                            out.write(buffer, 0, count)
                        }
                        val decoder = Charsets.UTF_8.newDecoder()
                            .onMalformedInput(java.nio.charset.CodingErrorAction.REPORT)
                            .onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT)
                        decoder.decode(java.nio.ByteBuffer.wrap(out.toByteArray())).toString()
                    } ?: error("Не удалось открыть список")
                }
                val parsed = DpiStrategyImport.parse(text)
                if (searching) return@launch
                changeStrategyDraft(parsed.lines.joinToString("\n")); chooseOwnStrategies()
                note = "Загружено ${parsed.lines.size} стратегий; повторов: ${parsed.duplicates}. Никакая строка не применяется автоматически."
            } catch (e: kotlinx.coroutines.CancellationException) { throw e }
            catch (e: Exception) { note = "Список не загружен: " + (e.message ?: "ошибка чтения UTF-8") }
        }
    }

    var autoApply by mutableStateOf(app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).getBoolean("auto_apply", false)); private set
    /** Explicit setup only: the user still starts VPN and grants Android consent. */
    fun prepareYoutubeVpn() {
        if (searching || DpiRuntime.running || DpiRuntime.state.value.phase == DpiPhase.STARTING) return
        val pkg = "com.google.android.youtube"
        val installed = runCatching { app.packageManager.getApplicationInfo(pkg, 0) }.isSuccess
        if (!installed) { note = "Официальное приложение YouTube не найдено. Выберите браузер/клиент на вкладке «Приложения»."; return }
        groups = setOf("youtube")
        strategyPrefs.edit().putString("groups", "youtube").apply()
        update(cfg.copy(mode = "vpn_only", apps = setOf(pkg), tcpFallback = true))
        note = "Выбран DPI VPN только для YouTube с TCP fallback (UDP/443 отключён). Запустите подбор, затем примените подтверждённую стратегию и разрешите VPN в Android."
    }

    fun changeAutoApply(value: Boolean) { autoApply = value; app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).edit().putBoolean("auto_apply", value).apply() }
    var saved by mutableStateOf(DpiSearch.loadSaved(app))
    var searching by mutableStateOf(false); private set
    var requestStart by mutableStateOf(false)
    var apps by mutableStateOf<List<AppRow>>(emptyList()); private set
    var appsLoading by mutableStateOf(false); private set
    var health by mutableStateOf<List<DpiProbe.Result>>(emptyList()); private set
    var healthStamp by mutableStateOf<DpiEvidence.Stamp?>(null); private set
    private var healthMonitor: Job? = null
    var checking by mutableStateOf(false); private set
    var applyingStrategy by mutableStateOf(false); private set
    private var lifecycleRevision = 0L
    val search = DpiSearch(app)
    private var job: TaskCenter.Tracked? = null

    private val autostartListener = android.content.SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
        if (key == DpiStore.AUTOSTART || key == null) cfg = cfg.copy(autostart = DpiStore.autostart(app))
    }
    init { DpiStore.prefs(app).registerOnSharedPreferenceChangeListener(autostartListener) }
    override fun onCleared() {
        DpiStore.prefs(app).unregisterOnSharedPreferenceChangeListener(autostartListener)
        super.onCleared()
    }
    fun update(n: DpiConfig) {
        cfg = n.copy(autostart = DpiStore.autostart(app))
        // Constructor edits remain drafts until the control gate accepts them.
        // Other settings (mode, autostart, app selection) retain their existing lifecycle.
        DpiStore.save(app, DpiControlGate.persistedWhileEditing(DpiStore.load(app), cfg))
    }
    fun strategyDraftPending(): Boolean = DpiControlGate.strategyDiffers(DpiStore.load(app), cfg)

    fun changeAutostart(enabled: Boolean) {
        DpiStore.setAutostart(app, enabled)
        cfg = cfg.copy(autostart = enabled)
    }

    /** Starting or stopping is a new user operation. Discard old one-shot
     * notes and prevent in-flight verification from reviving an old action. */
    fun manualLifecycleAction() {
        lifecycleRevision++
        note = ""
        requestStart = false
        healthMonitor?.cancel()
        healthStamp = null
        health = emptyList()
    }

    /** Verify candidate controls before replacing persisted or running strategy. */
    private fun applyCandidate(candidate: DpiConfig, startAfter: Boolean = false) {
        if (applyingStrategy) return
        viewModelScope.launch { applyCandidateNow(candidate, startAfter) }
    }

    private suspend fun applyCandidateNow(candidate: DpiConfig, startAfter: Boolean = false): Boolean {
        if (applyingStrategy) return false
        val expected = cfg
        val revision = lifecycleRevision
        applyingStrategy = true
        note = "Проверяю контрольные сайты до применения…"
        try {
            val tested = DpiRuntime.reloadCandidate(candidate)
            val result = withContext(Dispatchers.IO) { DpiControlGate.verify(app, tested, force = true) }
            if (revision != lifecycleRevision) return false
            if (cfg != expected || tested != DpiRuntime.reloadCandidate(candidate)) {
                note = "Настройки изменились — повторите проверку"; return false
            }
            if (!result.ok || !DpiControlGate.verified(app, tested)) {
                note = (if (!result.ok) result.message else "Сеть изменилась") + ". Прежняя стратегия не заменена."; return false
            }
            if (DpiRuntime.state.value.phase == DpiPhase.STARTING) {
                note = "Движок переключается — повторите применение после запуска"; return false
            }
            val before = DpiStore.load(app)
            val wasRunning = DpiRuntime.running
            DpiStore.save(app, candidate)
            if (wasRunning && !DpiRuntime.reload(app)) {
                DpiStore.save(app, before)
                note = "Новая стратегия не применена; прежняя сохранена"; return false
            }
            cfg = candidate
            // The restarting message belongs only to DpiRuntime.STARTING.
            // It must never linger in a ViewModel note after RUNNING or STOPPED.
            note = if (wasRunning) "" else result.message + ". Стратегия сохранена."
            if (startAfter && !wasRunning) requestStart = true
            return true
        } finally { applyingStrategy = false }
    }

    private fun candidate(line: String) = cfg.copy(line = line, useSimple = false,
        history = (listOf(line) + cfg.history.filter { it != line }).take(15))

    fun applyLine(line: String) = applyCandidate(candidate(line))

    fun applyResult(score: StrategyScore) {
        if (!DpiScoring.recommendable(score)) {
            note = "Эта стратегия не прошла контроль. Применение запрещено."; return
        }
        val p = search.progress.value
        val current = p.verified && p.finished && !p.running && score.qualified && score.rounds >= 2 &&
            p.network.isNotEmpty() && p.network == DpiSearch.networkKey(app) &&
            p.configKey == DpiEvidence.configKey(cfg) &&
            search.results.value.any { it.line == score.line && it.qualified } && !DpiSearch.vpnActive(app) && !p.ownVpn
        applyCandidate(candidate(score.line), startAfter = current)
    }

    private data class VideoPending(val token: String,val key: String,val network:String,val cfgKey:String)
    private var videoPending:VideoPending?=null
    var videoTesting by mutableStateOf(false); private set
    private var videoReceipts by mutableStateOf(DpiVideoAwards.read(app));private set

    internal fun videoReceiptsFor(scores:List<StrategyScore>):Map<String,DpiVideoReceipt> {
        val network=DpiControlGate.network(app)
        if(network.isBlank())return emptyMap()
        val config=DpiEvidence.configKey(cfg)
        val now=System.currentTimeMillis()
        return scores.mapNotNull { score ->
            videoReceipts[DpiVideoAwards.key(network,config,score.line)]?.takeIf { it.fresh(now) }?.let { score.line to it }
        }.toMap()
    }
    /** Start a separate visible test only after a fresh all-control check. No
     * selected profile, running engine or saved route is changed. */
    fun testVideo(score:StrategyScore, launchTest:(Intent)->Unit) {
        if(videoTesting || searching || applyingStrategy || !DpiScoring.recommendable(score))return
        val selected=cfg.copy(line=score.line,useSimple=false)
        val cfgKey=DpiEvidence.configKey(selected)
        val network=DpiControlGate.network(app)
        if(network.isBlank()) { note="Для видео-теста нужна физическая сеть самого Контура.";return }
        val revision=lifecycleRevision
        videoTesting=true
        note="Проверяю контрольные сайты перед видео-тестом…"
        viewModelScope.launch {
            try {
                val result=withContext(Dispatchers.IO) { DpiControlGate.verify(app,selected,force=true) }
                if(!result.ok || !DpiControlGate.verified(app,selected) || network!=DpiControlGate.network(app) ||
                    cfgKey!=DpiEvidence.configKey(cfg) || revision!=lifecycleRevision) {
                    note=if(!result.ok)result.message else "Сеть или настройки изменились — повторите проверку"
                    videoTesting=false;return@launch
                }
                val token=java.util.UUID.randomUUID().toString()
                videoPending=VideoPending(token,DpiVideoAwards.key(network,cfgKey,score.line),network,cfgKey)
                note=""
                launchTest(Intent(app,DpiVideoTestActivity::class.java)
                    .putExtra(DpiVideoTestActivity.EXTRA_TOKEN,token)
                    .putExtra(DpiVideoTestActivity.EXTRA_NETWORK,network)
                    .putExtra(DpiVideoTestActivity.EXTRA_LINE,score.line)
                    .putStringArrayListExtra(DpiVideoTestActivity.EXTRA_ARGS,ArrayList(selected.args(0).drop(2))))
            } catch (e:kotlinx.coroutines.CancellationException) { videoTesting=false;throw e }
            catch (_:Exception) { videoPending=null;videoTesting=false;note="Не удалось открыть изолированный видео-тест." }
        }
    }
    fun videoResult(data:Intent?) {
        val pending=videoPending
        videoPending=null;videoTesting=false
        if(pending==null || data==null || data.getStringExtra(DpiVideoTestActivity.EXTRA_TOKEN)!=pending.token)return
        if(DpiControlGate.network(app)!=pending.network || DpiEvidence.configKey(cfg)!=pending.cfgKey) {
            note="Сеть или настройки изменились. Видео-тест отброшен.";return
        }
        val receipt=DpiVideoReceipt(data.getIntExtra("clips",-1),data.getIntExtra("stable",-1),
            data.getLongExtra("bytes",-1),data.getLongExtra("played",-1),System.currentTimeMillis())
        if(!receipt.valid) { note="Достоверное видео-подтверждение не получено.";return }
        DpiVideoAwards.save(app,pending.key,receipt)
        videoReceipts=DpiVideoAwards.read(app)
        note=if(receipt.clips>0) "Видео: ${receipt.clips}/2 подтверждено, стабильно ${receipt.stable}/2"
            else "Видео не подтверждено; медаль за видео не присвоена."
    }

    fun applyPreset(p: DpiPresets.Preset) = applyLine(p.line)

    /** Constructor and command line stay available; only a passing candidate is applied. */
    fun restartNow() = applyCandidate(cfg)

    /** Проверка «работает ли сейчас»: открывает выбранные сайты через запущенный обход и показывает результат по каждому. */
    fun runHealth() {
        if (checking) return
        val chosen = (DpiSites.domainsOf(groups) + DpiSites.parse(custom)).distinct()
        val sites = (DpiEvidence.quickSites(chosen, 8) + DpiSites.control.first()).distinct()
        checking = true
        val revision = lifecycleRevision
        healthMonitor?.cancel()
        health = emptyList(); healthStamp = null
        viewModelScope.launch {
            try {
                val stamp = withContext(Dispatchers.IO) { DpiRuntime.evidenceStamp(app) }
                if (revision != lifecycleRevision) return@launch
                if (stamp == null) { note = "Нет активного движка или однозначно определённой физической сети"; return@launch }
                val result = withContext(Dispatchers.IO) {
                    val pool = Executors.newFixedThreadPool(sites.size.coerceAtLeast(1))
                    try { sites.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, stamp.port, 6000) } }.map { it.get() } } finally { pool.shutdownNow() }
                }
                if (revision != lifecycleRevision) return@launch
                val actualStamp = withContext(Dispatchers.IO) { DpiRuntime.evidenceStamp(app) }
                if (revision != lifecycleRevision) return@launch
                if (!stamp.matches(actualStamp)) {
                    note = "Движок, стратегия или сеть изменились. Результат проверки отброшен."
                    return@launch
                }
                healthStamp = stamp; health = result
                healthMonitor = viewModelScope.launch {
                    while (healthStamp == stamp) {
                        kotlinx.coroutines.delay(1500)
                        val now = withContext(Dispatchers.IO) { DpiRuntime.evidenceStamp(app) }
                        if (!stamp.matches(now)) {
                            if (healthStamp == stamp) { health = emptyList(); healthStamp = null; note = "Прежняя проверка не актуальна: изменились движок или сеть." }
                            break
                        }
                    }
                }
            } catch (x: kotlinx.coroutines.CancellationException) { throw x }
            catch (x: Exception) { if (revision == lifecycleRevision) note = "Проверка прервана: " + (x.message ?: x.javaClass.simpleName) }
            finally { checking = false }
        }
    }

    /** Пробный запуск движка с текущей строкой: ловит неверные ключи до реального включения. */
    fun validateLine() {
        val line = cfg.effectiveLine()
        DpiStrategySafety.reason(if (cfg.useSimple) cfg.simple.toLine() else cfg.line)?.let { note = it; return }
        val revision = lifecycleRevision
        note = "Проверяю строку…"
        viewModelScope.launch {
            val err = withContext(Dispatchers.IO) {
                val e = DpiEngine(app)
                try { e.startIsolated(DpiArgs.build(line, 0, cfg.sni).drop(2), 1500) } finally { e.stop() }
            }
            if (revision == lifecycleRevision) note = err ?: "Ключи приняты byedpi. Доступ к сайтам проверяется при применении."
        }
    }

    fun startSearch(autoApply: Boolean) {
        if (searching || applyingStrategy || videoTesting) return
        val sites = (DpiSites.domainsOf(groups) + DpiSites.parse(custom)).distinct()
        val strategies = if (ownStrategies) try { DpiStrategyImport.parse(strategyDraft).lines }
            catch (e: IllegalArgumentException) { note = "Свой список: " + e.message; return }
            else if (fullList) DpiStrategies.all else DpiStrategies.quick()
        note = ""
        searching = true
        val revision = lifecycleRevision
        search.prepare()
        job = TaskCenter.launchTracked(viewModelScope,TaskCenter.Kind.DPI_SEARCH,"Подбор DPI","Стратегий: ${strategies.size}") { task ->
            val progress = launch { search.progress.collect { p ->
                task.progress(if(p.total > 0) p.done.toFloat()/p.total else -1f,p.phase.ifBlank { p.message })
            } }
            try {
                search.run(DpiSearch.Config(sites, strategies, parallel.toInt(), timeout.toInt(), 7, cfg.sni, compareAllSites = true, settings = cfg,
                    preExcluded = if (ownStrategies) 0 else DpiStrategies.excludedCount))
                saved = search.results.value.filter { it.full }.ifEmpty { DpiSearch.loadSaved(app) }
                cfg = cfg.copy(searchSites = DpiStore.load(app).searchSites)
                if (autoApply && revision == lifecycleRevision) {
                    val p = search.progress.value
                    val best = DpiScoring.bestForAuto(p, DpiSearch.networkKey(app), DpiSearch.vpnActive(app), search.results.value)
                    if (best != null && p.configKey == DpiEvidence.configKey(cfg)) { applyCandidateNow(candidate(best.line), startAfter = true) }
                    else if (p.verified) note = if (p.ownVpn) "Стратегии проверены. Автозапуск не заменяет текущий VPN."
                    else "Сеть изменилась — автоматический запуск отменён"
                }
                val final = search.progress.value
                if (final.verified) task.done("Подбор завершён; воспроизведение не проверялось")
                else task.failed(final.message.ifBlank { "Нет подтверждённого результата" })
            } catch (e: kotlinx.coroutines.CancellationException) {
                search.finish("Подбор остановлен")
                throw e
            } catch (e: Exception) {
                search.finish("Не удалось выполнить подбор: " + (e.message ?: e.javaClass.simpleName))
                task.failed("Не удалось выполнить подбор")
            } finally { progress.cancel(); searching = false }
        }
    }

    fun stopSearch() { job?.cancel() }

    fun loadApps(force: Boolean = false) {
        if ((apps.isNotEmpty() && !force) || appsLoading) return
        appsLoading = true
        viewModelScope.launch {
            apps = withContext(Dispatchers.IO) {
                val pm = app.packageManager
                val list = pm.queryIntentActivities(Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)
                list.mapNotNull { r ->
                    val ai = r.activityInfo?.applicationInfo ?: return@mapNotNull null
                    if (ai.packageName == app.packageName) null
                    else AppRow(ai.packageName, r.loadLabel(pm).toString(), (ai.flags and android.content.pm.ApplicationInfo.FLAG_SYSTEM) != 0)
                }.distinctBy { it.pkg }.sortedBy { it.label.lowercase() }
            }
            appsLoading = false
        }
    }

    fun toggleApp(pkg: String) {
        val n = if (pkg in cfg.apps) cfg.apps - pkg else cfg.apps + pkg
        update(cfg.copy(apps = n))
    }

    fun refreshSaved() { saved = DpiSearch.loadSaved(app) }
}
