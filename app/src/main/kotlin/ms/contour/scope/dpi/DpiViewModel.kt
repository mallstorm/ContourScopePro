package ms.contour.scope.dpi

import android.app.Application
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
    var parallel by mutableStateOf(1f)
    var timeout by mutableStateOf(7f)
    var fullList by mutableStateOf(false)
    var autoApply by mutableStateOf(app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).getBoolean("auto_apply", false)); private set
    fun changeAutoApply(value: Boolean) { autoApply = value; app.getSharedPreferences("dpi_ui", android.content.Context.MODE_PRIVATE).edit().putBoolean("auto_apply", value).apply() }
    var saved by mutableStateOf(DpiSearch.loadSaved(app))
    var searching by mutableStateOf(false); private set
    var requestStart by mutableStateOf(false)
    var apps by mutableStateOf<List<AppRow>>(emptyList()); private set
    var appsLoading by mutableStateOf(false); private set
    var health by mutableStateOf<List<DpiProbe.Result>>(emptyList()); private set
    var checking by mutableStateOf(false); private set
    val search = DpiSearch(app)
    private var job: Job? = null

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
        DpiStore.save(app, cfg)
    }
    fun changeAutostart(enabled: Boolean) {
        DpiStore.setAutostart(app, enabled)
        cfg = cfg.copy(autostart = enabled)
    }

    /** Делает строку активной; если обход уже работает — сразу перезапускает движок с ней. */
    fun applyLine(line: String) {
        cfg = DpiStore.applyLine(app, line)
        note = if (DpiRuntime.running) { DpiRuntime.reload(app); "Стратегия сохранена, перезапускаю локальный движок" }
            else if (cfg.mode == "proxy") "Стратегия сохранена. Режим прокси не маршрутизирует YouTube сам по себе."
            else "Стратегия сохранена. Чтобы проверить приложение, включите DPI VPN."
    }

    fun applyResult(score: StrategyScore) {
        val p = search.progress.value
        val current = p.verified && p.finished && !p.running && score.qualified && score.rounds >= 2 &&
            p.network.isNotEmpty() && p.network == DpiSearch.networkKey(app) &&
            p.configKey == DpiEvidence.configKey(cfg) &&
            search.results.value.any { it.line == score.line && it.qualified } && !DpiSearch.vpnActive(app)
        applyLine(score.line)
        if (current && !DpiRuntime.running) {
            requestStart = true
            note = if (cfg.mode == "proxy") "Запускаю локальный прокси. Для YouTube выберите DPI VPN или карточку DPI."
            else "Запускаю выбранный режим DPI; воспроизведение YouTube проверяется отдельно."
        } else if (!current) note = "Пробная стратегия сохранена. Повторное подтверждение для текущего режима/сети отсутствует."
    }

    fun applyPreset(p: DpiPresets.Preset) = applyLine(p.line)

    /** Применяет изменённые настройки (строка, SNI, список доменов) к уже работающему обходу. */
    fun restartNow() {
        if (DpiRuntime.running) { DpiRuntime.reload(app); note = "Обход перезапущен с новыми настройками" } else note = "Обход не запущен — настройки применятся при запуске"
    }

    /** Проверка «работает ли сейчас»: открывает выбранные сайты через запущенный обход и показывает результат по каждому. */
    fun runHealth() {
        if (checking) return
        val port = DpiRuntime.port
        if (port <= 0) { note = "Сначала запустите обход"; return }
        val chosen = (DpiSites.domainsOf(groups) + DpiSites.parse(custom)).distinct()
        val sites = (DpiEvidence.quickSites(chosen, 8) + DpiSites.control.first()).distinct()
        checking = true
        health = emptyList()
        viewModelScope.launch {
            try { health = withContext(Dispatchers.IO) {
                val pool = Executors.newFixedThreadPool(sites.size.coerceAtLeast(1))
                try { sites.map { h -> pool.submit<DpiProbe.Result> { DpiProbe.https(h, port, 6000) } }.map { it.get() } } finally { pool.shutdownNow() }
            }
            } catch (x: kotlinx.coroutines.CancellationException) { throw x }
            catch (x: Exception) { note = "Проверка прервана: " + (x.message ?: x.javaClass.simpleName) }
            finally { checking = false }
        }
    }

    /** Пробный запуск движка с текущей строкой: ловит неверные ключи до реального включения. */
    fun validateLine() {
        val line = cfg.effectiveLine()
        note = "Проверяю строку…"
        viewModelScope.launch {
            val err = withContext(Dispatchers.IO) {
                val e = DpiEngine(app)
                try { e.start(DpiArgs.build(line, DpiEngine.freePort(), cfg.sni), 1500) } finally { e.stop() }
            }
            note = err ?: "Строка принята byedpi"
        }
    }

    fun startSearch(autoApply: Boolean) {
        if (searching) return
        val sites = (DpiSites.domainsOf(groups) + DpiSites.parse(custom)).distinct()
        val strategies = if (fullList) DpiStrategies.all else DpiStrategies.quick()
        note = ""
        searching = true
        search.prepare()
        job = viewModelScope.launch {
            try {
                search.run(DpiSearch.Config(sites, strategies, parallel.toInt(), timeout.toInt(), 8, cfg.sni, compareAllSites = fullList, settings = cfg))
                saved = search.results.value.filter { it.full }.ifEmpty { DpiSearch.loadSaved(app) }
                cfg = DpiStore.load(app)
                if (autoApply) {
                    val p = search.progress.value
                    val best = DpiScoring.bestForAuto(p, DpiSearch.networkKey(app), DpiSearch.vpnActive(app), search.results.value)
                    if (best != null && p.configKey == DpiEvidence.configKey(cfg)) { applyResult(best) }
                    else if (p.verified) note = "Сеть изменилась — автоматический запуск отменён"
                }
            } catch (e: kotlinx.coroutines.CancellationException) {
                search.finish("Подбор остановлен")
                throw e
            } catch (e: Exception) {
                search.finish("Не удалось выполнить подбор: " + (e.message ?: e.javaClass.simpleName))
            } finally { searching = false }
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
