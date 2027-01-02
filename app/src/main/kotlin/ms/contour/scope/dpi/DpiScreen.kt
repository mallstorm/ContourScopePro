@file:OptIn(ExperimentalLayoutApi::class)

package ms.contour.scope.dpi

import ms.contour.scope.design.AppSlider
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.MonoBlock
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.copyText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import android.app.Activity
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.core.graphics.drawable.toBitmap
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.delay

private val tabs = listOf("Старт", "Подбор", "Стратегия", "Приложения", "Журнал")

@Composable
fun DpiScreen(vm: DpiViewModel = viewModel()) {
    val context = LocalContext.current
    var tab by remember { mutableIntStateOf(0) }
    val state by DpiRuntime.state.collectAsState()
    var conflict by remember { mutableStateOf(false) }

    fun launch() {
        val cfg = vm.cfg
        if (vm.strategyDraftPending()) { vm.note = "Стратегия изменена: сначала нажмите «Применить сейчас» во вкладке «Стратегия»."; return }
        if (!DpiEngine.available(context)) { vm.note = "byedpi недоступен: устройство не arm64 или файл не найден"; return }
        try { if (!DpiRuntime.startService(context, cfg)) vm.note = "VPN занят другим режимом. Сначала остановите его." }
        catch (e: Exception) { vm.note = e.message ?: "Android отклонил запуск" }
    }
    val consent = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { r ->
        if (r.resultCode == Activity.RESULT_OK) launch() else vm.note = "Разрешение VPN не выдано"
    }
    fun begin() {
        vm.note = ""
        if (vm.cfg.isVpn) {
            if (DpiRuntime.contourScopeVpnBusy(context)) { conflict = true; return }
            val intent = DpiRuntime.vpnConsent(context)
            if (intent != null) consent.launch(intent) else launch()
        } else launch()
    }
    LaunchedEffect(vm.requestStart) { if (vm.requestStart) { vm.requestStart = false; if (!DpiRuntime.running) begin() } }
    LaunchedEffect(state.phase) { while (true) { DpiRuntime.refreshLog(); delay(2000) } }

    if (conflict) AlertDialog(
        onDismissRequest = { conflict = false },
        title = { Text("VPN уже занят") },
        text = { Text("Сейчас работает VPN «Контур» (Hosts/Xray). Android допускает только один VPN. Можно остановить его и включить DPI-VPN, либо включить обход внутри VPN «Контур» — тогда Xray будет выходить в сеть через byedpi.") },
        confirmButton = {
            TextButton({
                conflict = false
                ms.contour.scope.vpn.session.VpnSessionManager.stopHosts(context)
                vm.note = "Дождитесь остановки VPN и снова нажмите включение DPI"
            }) { Text("Остановить и включить") }
        },
        dismissButton = {
            Row {
                TextButton({ conflict = false; vm.update(vm.cfg.copy(chainXray = true)); vm.note = "Включено «Обход внутри VPN «Контур»». Перезапустите VPN ContourScope." }) { Text("Внутри VPN «Контур»") }
                TextButton({ conflict = false }) { Text("Отмена") }
            }
        },
    )

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.padding(horizontal = 12.dp, vertical = 6.dp).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            tabs.forEachIndexed { i, t -> MiniChip(t, tab == i) { tab = i } }
        }
        when (tab) {
            0 -> RunTab(vm, state, onToggle = {
                vm.manualLifecycleAction()
                if (state.phase == DpiPhase.STOPPED || state.phase == DpiPhase.ERROR) begin()
                else DpiRuntime.stopService(context)
            })
            1 -> SearchTab(vm)
            2 -> StrategyTab(vm, state)
            3 -> AppsTab(vm)
            else -> LogTab(state)
        }
    }
}

@Composable
private fun RunTab(vm: DpiViewModel, state: DpiState, onToggle: () -> Unit) {
    val context = LocalContext.current
    val cfg = vm.cfg
    val vpnSlot by ms.contour.scope.vpn.session.VpnSessionManager.state.collectAsState()
    val vpnActive = vpnSlot.owner == ms.contour.scope.vpn.session.VpnOwner.DPI_VPN && vpnSlot.phase == ms.contour.scope.vpn.session.VpnPhase.ACTIVE
    var help by remember { mutableStateOf(false) }
    val running = state.phase == DpiPhase.RUNNING
    val shownPort = if (running) state.port else cfg.port
    val activeLine = state.line.ifBlank { cfg.effectiveLine() }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 12.dp, vertical = 4.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        // ───── статус ─────
        SoftCard {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Обход блокировок (DPI)", style = MaterialTheme.typography.titleMedium)
                    Text(
                        when (state.phase) {
                            DpiPhase.RUNNING -> if (state.mode.startsWith("vpn")) { if (vpnActive) "VPN активен" else "Прокси готов, VPN подключается" } else "Локальный прокси · порт ${state.port}"
                            DpiPhase.STARTING, DpiPhase.ERROR -> state.message
                            else -> if (!DpiEngine.available(context)) "Движок недоступен на этом устройстве" else "Выключен"
                        }, style = MaterialTheme.typography.bodySmall, color = if (state.phase == DpiPhase.ERROR) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(top = 2.dp),
                    )
                }
                val (label, c, s) = when (state.phase) {
                    DpiPhase.RUNNING -> if (state.mode.startsWith("vpn") && !vpnActive) Triple("Запуск VPN", tones.warn, tones.warnSoft) else Triple(if (vpnActive) "VPN активен" else "Прокси готов", tones.good, MaterialTheme.colorScheme.surfaceContainerHigh)
                    DpiPhase.STARTING -> Triple("Запуск", tones.warn, tones.warnSoft)
                    DpiPhase.ERROR -> Triple("Ошибка", tones.bad, tones.badSoft)
                    else -> Triple("Выключен", MaterialTheme.colorScheme.onSurfaceVariant, MaterialTheme.colorScheme.surfaceContainerHigh)
                }
                Pill(label, c, s)
            }
            Text("Стратегия: " + DpiPresets.titleOf(activeLine), style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(top = 6.dp))
            if (running) {
                val traffic = state.gatewayTraffic
                Text(if (traffic == null) "Шлюз: ожидание статистики" else
                    (if (traffic.active) "Идёт трафик · " else "Нет текущей передачи · ") + traffic.totals(),
                    style = MaterialTheme.typography.bodyMedium)
                if (traffic != null) Text(traffic.rates() + " · с запуска процесса", style = MaterialTheme.typography.bodySmall)
                Text("Все клиенты локального DPI, включая проверочные запросы. SOCKS5 не сообщает имя приложения.",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (running && state.mode.startsWith("vpn")) {
                val counters = state.tunnelCounters
                Text(counters?.let { "TUN: TX ${it.txPackets} пак. · RX ${it.rxPackets} пак. (весь туннель, не только YouTube)" }
                    ?: "TUN: статистика пока недоступна", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (running && DpiRuntime.interfaceChangePending(cfg)) Text("Часть настроек сохранена, но не применена к текущему интерфейсу VPN. Перезапустите DPI.", style = MaterialTheme.typography.bodySmall, color = tones.warn)
            if (running && state.lastCheck.isNotBlank()) Text("Проверка наблюдателя: ${state.lastCheck}", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (running && state.switches > 0) Text("Стратегия менялась автоматически: ${state.switches}", style = MaterialTheme.typography.bodySmall, color = tones.warn)
            Button(onToggle, Modifier.fillMaxWidth().padding(top = 8.dp).height(44.dp), enabled = DpiEngine.available(context) && state.phase != DpiPhase.STARTING && !(running && state.mode == "chain")) {
                Text(if (running && state.mode == "chain") "Используется другим разделом" else if (running) "Остановить" else "Запустить")
            }
            if (vm.strategyDraftPending()) Text("Черновик стратегии: требуется применение с контролем", style = MaterialTheme.typography.bodySmall, color = tones.warn)
            if (vm.note.isNotBlank()) Text(vm.note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary, modifier = Modifier.padding(top = 6.dp))
            if (DpiRuntimeFail.last.isNotBlank() && !running) Text("Сбой VPN: " + DpiRuntimeFail.last, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error, modifier = Modifier.padding(top = 4.dp))
        }

        // ───── профили ─────
        SoftCard {
            Text("Готовые профили", style = MaterialTheme.typography.titleMedium)
            val current = DpiPresets.byLine(cfg.line)
            FlowRow(Modifier.padding(top = 6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                DpiPresets.all.forEach { p -> MiniChip(p.title, !cfg.useSimple && current?.id == p.id) { vm.applyPreset(p) } }
            }
            Text(if (cfg.useSimple) "Сейчас используется конструктор (вкладка «Стратегия»)." else current?.hint ?: "Сейчас задана своя строка ключей (вкладка «Стратегия»). Профиль заменит её.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 6.dp))
        }

        // ───── способ подключения ─────
        SoftCard {
            Text("Как подключить", style = MaterialTheme.typography.titleMedium)
            val modes = listOf(
                Triple("proxy", "Прокси без VPN", "SOCKS5 127.0.0.1:${cfg.port}. Для встроенного браузера и приложений с настройкой прокси (Telegram). VPN-слот свободен."),
                Triple("vpn_only", "VPN: только выбранные", "Через обход идут только отмеченные приложения (вкладка «Приложения»)."),
                Triple("vpn_except", "VPN: все, кроме выбранных", "Всё в обходе, кроме отмеченных (банки, игры)."),
                Triple("vpn_all", "VPN: все приложения", "Трафик приложений через обход, кроме самого Контура."),
            )
            modes.forEach { (id, title, text) ->
                Row(Modifier.fillMaxWidth().clickable { vm.update(cfg.copy(mode = id)) }.padding(vertical = 2.dp), verticalAlignment = Alignment.Top) {
                    RadioButton(cfg.mode == id, { vm.update(cfg.copy(mode = id)) }, Modifier.size(36.dp))
                    Column(Modifier.padding(top = 8.dp)) {
                        Text(title, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                        Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }
            if (running && cfg.mode != state.mode) Text("Режим изменён — остановите и запустите обход заново.", style = MaterialTheme.typography.bodySmall, color = tones.warn)
        }

        if (!cfg.isVpn) SoftCard {
            Text("Использовать прокси", style = MaterialTheme.typography.titleMedium)
            Text("Адрес: 127.0.0.1, порт $shownPort. Приложение пойдёт через обход, только если умеет работать с SOCKS5.", style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 2.dp, bottom = 6.dp))
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton({
                    try { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("tg://socks?server=127.0.0.1&port=$shownPort")).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
                    catch (e: Exception) { toast(context, "Telegram не установлен") }
                }, Modifier.height(36.dp)) { Text("Добавить в Telegram") }
                OutlinedButton({ copyText(context, "127.0.0.1:$shownPort") }, Modifier.height(36.dp)) { Text("Копировать адрес") }
            }
            SwitchLine("Встроенный браузер «Контур» — через обход", "Обычные сайты в браузере приложения идут через byedpi", cfg.browserViaDpi) { vm.update(cfg.copy(browserViaDpi = it)) }
        }

        SoftCard {
            Text("Дополнительно", style = MaterialTheme.typography.titleMedium)
            SwitchLine("Следить и менять стратегию сам", "Раз в ~75 с открываю заблокированные сайты через обход; если перестали — перехожу на следующую лучшую стратегию из подбора", cfg.watchdog) { vm.update(cfg.copy(watchdog = it)) }
            SwitchLine("Восстанавливать после перезагрузки", "Включение обхода запоминается автоматически. «Выключить» отменяет восстановление. VPN требует ранее выданного разрешения.", cfg.autostart) { vm.changeAutostart(it) }
            SwitchLine("Обход внутри VPN «Контур» (Xray)", "Xray выходит в сеть через byedpi: сервер VPN подключается в обход блокировки. Экспериментально", cfg.chainXray) { vm.update(cfg.copy(chainXray = it)) }
            Text("Движок: byedpi (hufrea, MIT), отдельный процесс. Строка: ${activeLine.take(90)}", style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 8.dp))
        }

        // ───── справка ─────
        SoftCard(onClick = { help = !help }) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Как это работает и как пользоваться", style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
                Icon(if (help) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore, null)
            }
            if (help) Text(DPI_HELP, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 6.dp))
        }
    }
}

private const val DPI_HELP = "Что это. Многие провайдеры блокируют сайты не по адресу, а по «отпечатку» первого пакета защищённого соединения: в нём открытым текстом написано имя сайта (SNI). Это называется DPI. " +
    "byedpi — маленькая программа внутри приложения: она слегка ломает этот первый пакет (режет на куски, меняет порядок, добавляет фальшивый пакет), чтобы фильтр его не узнал, а сайт всё равно понял.\n\n" +
    "Это не VPN: трафик не шифруется дополнительно и ваш IP не меняется. Обход помогает, если блокировка идёт по имени сайта. Если сайт закрыт по IP целиком — нужен VPN-сервер (раздел VPN).\n\n" +
    "Как пользоваться:\n1. Выключите VPN. Откройте вкладку «Подбор», отметьте сайты и включите автоприменение при необходимости.\n" +
    "2. Выберите способ подключения. «Прокси» — для встроенного браузера «Контур» (включите переключатель) и приложений с настройкой SOCKS5, например Telegram. «VPN» — чтобы направить через обход выбранные или все приложения.\n" +
    "3. Нажмите «Проверить сейчас»: увидите, какие сайты открываются через обход.\n" +
    "4. Если сайты вдруг перестали открываться, наблюдатель сам переключит стратегию; можно и вручную выбрать профиль или повторить подбор.\n\n" +
    "Важно. Рабочая стратегия зависит от провайдера и сети: при смене Wi-Fi/мобильной сети подбор лучше повторить. " +
    "UDP/QUIC (часть YouTube, голос Discord) byedpi не обходит — в браузере отключите QUIC. Если строка стратегии неверна, обход запустится с базовой."

@Composable
private fun SwitchLine(title: String, text: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyMedium)
            Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked, onChange)
    }
}

@Composable
private fun SearchTab(vm: DpiViewModel) {
    val context = LocalContext.current
    val progress by vm.search.progress.collectAsState()
    val results by vm.search.results.collectAsState()
    val checks by vm.search.checks.collectAsState()
    var showAllRejected by remember(progress.running) { mutableStateOf(false) }
    val rejected = checks.filterNot(DpiScoring::recommendable)
    val dpiState by DpiRuntime.state.collectAsState()
    val strategyImport = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.importStrategies(uri)
    }
    val historical = !progress.running && !progress.finished && results.isEmpty() && vm.saved.isNotEmpty()
    val rawShown = if (historical) vm.saved else results
    val accepted = rawShown.filter(DpiScoring::recommendable)
    val excluded = rawShown.size - accepted.size
    val currentEvidence = progress.verified && progress.network.isNotEmpty() &&
        progress.network == DpiSearch.networkKey(context) && progress.configKey == DpiEvidence.configKey(vm.cfg) &&
        !DpiSearch.vpnActive(context) && !progress.ownVpn
    val freshSearch = !historical && progress.finished && System.currentTimeMillis()-progress.finishedAt in 0L..6*60*60*1000L && progress.network.isNotBlank() &&
        progress.network == DpiSearch.networkKey(context) && progress.configKey == DpiEvidence.configKey(vm.cfg)
    val youtubeSelected = "youtube" in vm.groups
    val receipts=if(youtubeSelected)vm.videoReceiptsFor(accepted) else emptyMap()
    val shown = DpiVideoAwards.top(accepted, { receipts[it.line] }, freshSearch)
    val videoLauncher=rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { r ->
        vm.videoResult(if(r.resultCode==Activity.RESULT_OK)r.data else null)
    }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        item {
            SoftCard {
                Text("Подбор стратегии", style = MaterialTheme.typography.titleMedium)
                Text("Проверка реальных имён через SOCKS5, без принудительного DoH IPv4. До семи отдельных процессов одновременно, с ограничением числа сетевых запросов. Лучшие проходят три прогона: сайт, API, HTTPS CDN и обычные сайты. Отдельный видео-тест подтверждает реальное воспроизведение двух роликов. Подбор идёт по обычной сети. Если VPN перехватывает сам Контур, его нужно остановить.",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 2.dp, bottom = 8.dp))
                if (vm.cfg.mode == "proxy") Text("Сейчас выбран SOCKS5: YouTube-приложение само его не использует. Для него настройте DPI VPN или маршрутизацию.", style = MaterialTheme.typography.bodySmall, color = tones.warn, modifier = Modifier.padding(bottom = 6.dp))
                if (vm.cfg.mode != "vpn_only" || vm.cfg.apps != setOf("com.google.android.youtube")) {
                    OutlinedButton(vm::prepareYoutubeVpn, enabled = !vm.searching &&
                        (dpiState.phase == DpiPhase.STOPPED || dpiState.phase == DpiPhase.ERROR), modifier = Modifier.fillMaxWidth()) { Text("Настроить DPI VPN только для YouTube") }
                }
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    DpiSites.groups.forEach { g -> FilterChip(g.id in vm.groups, { vm.toggleGroup(g.id) }, label = { Text(g.title) }, enabled = !vm.searching) }
                }
                OutlinedTextField(vm.custom, { vm.custom = it }, Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("Свои сайты (через пробел)") }, enabled = !vm.searching, minLines = 1, maxLines = 3)
                FlowRow(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilterChip(!vm.ownStrategies && !vm.fullList, { vm.chooseBuiltIn(false) }, label = { Text("Быстро (${DpiStrategies.quick().size})") }, enabled = !vm.searching)
                    FilterChip(!vm.ownStrategies && vm.fullList, { vm.chooseBuiltIn(true) }, label = { Text("Полный (${DpiStrategies.all.size})") }, enabled = !vm.searching)
                    FilterChip(vm.ownStrategies, vm::chooseOwnStrategies, label = { Text("Свой список") }, enabled = !vm.searching)
                }
                if (vm.ownStrategies) {
                    OutlinedButton(onClick = { strategyImport.launch(arrayOf("text/plain", "application/octet-stream")) },
                        enabled = !vm.searching, modifier = Modifier.fillMaxWidth()) { Text("Загрузить TXT со стратегиями") }
                    OutlinedTextField(vm.strategyDraft, vm::changeStrategyDraft, Modifier.fillMaxWidth(),
                        minLines = 4, maxLines = 7, enabled = !vm.searching, label = { Text("Одна стратегия на строку") },
                        supportingText = { Text("До 256 строк. Подбор проверяет их, но не включает без подтверждения.") },
                        textStyle = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace))
                }
                Text("Параллельных стратегий: ${vm.parallel.toInt()} из ${DpiSearchConcurrency.MAX_WORKERS}", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 8.dp))
                AppSlider(vm.parallel, { vm.changeParallel(it) }, valueRange = 1f..DpiSearchConcurrency.MAX_WORKERS.toFloat(),
                    steps = DpiSearchConcurrency.MAX_WORKERS - 2, enabled = !vm.searching)
                Text("Время ожидания: ${vm.timeout.toInt()} с", style = MaterialTheme.typography.labelMedium)
                AppSlider(vm.timeout, { vm.timeout = it }, valueRange = 3f..10f, steps = 6, enabled = !vm.searching)
                SwitchLine("Автоматически применить и включить", "Только лучшая полностью проверенная стратегия текущей сети", vm.autoApply) { if (!vm.searching) vm.changeAutoApply(it) }
                if (vm.note.isNotBlank()) Text(vm.note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary)
                Button(onClick = { if (vm.searching) vm.stopSearch() else vm.startSearch(vm.autoApply) },
                    modifier = Modifier.fillMaxWidth().padding(top = 8.dp), enabled = !vm.applyingStrategy && !vm.videoTesting) {
                    Text(if (vm.searching) "Остановить подбор" else "Подобрать стратегию")
                }
                OutlinedButton(onClick = { vm.runHealth() }, modifier = Modifier.fillMaxWidth(),
                    enabled = DpiRuntime.running && !vm.checking && !vm.searching) {
                    Text(if (vm.checking) "Проверяю…" else "Проверить активную стратегию")
                }
            }
        }
        if (progress.running || progress.finished) item { DpiSearchStatus(progress) }
        if (shown.isEmpty() && progress.checked > 0) item {
            Text("Подходящих стратегий пока нет. Ниже показано, почему проверки не прошли. Неудачные стратегии не предлагаются к применению.",
                style = MaterialTheme.typography.bodySmall, color = tones.warn)
        }
        if (vm.health.isNotEmpty()) item {
            SoftCard {
                Text("Проверка активного локального SOCKS5 (не воспроизведение видео)", style = MaterialTheme.typography.titleSmall)
                vm.healthStamp?.let { Text("Проверенная стратегия: " + DpiPresets.titleOf(it.line) + " · порт ${it.port}", style = MaterialTheme.typography.bodySmall) }
                vm.health.forEach { r ->
                    val passed = DpiEvidence.meetsCriterion(r)
                    Row(Modifier.fillMaxWidth().padding(vertical = 3.dp), verticalAlignment = Alignment.CenterVertically) {
                        Text(if (passed) "✓" else "•", color = if (passed) tones.good else tones.warn, modifier = Modifier.width(18.dp))
                        Text(r.host, Modifier.weight(1f), style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(if (passed && DpiEvidence.isTransportTarget(r.host)) "HTTPS ${r.status ?: "—"} · транспорт" else if (passed) "HTTP ${r.status ?: "—"} · ${r.ms} мс" else r.reason, style = MaterialTheme.typography.labelSmall, modifier = Modifier.weight(1f))
                    }
                }
            }
        }
        if (excluded > 0) item {
            Text("Исключено из результатов: $excluded. Стратегии с провалом контроля или конфликтом разрезов не применяются.",
                style = MaterialTheme.typography.bodySmall, color = tones.warn)
        }
        if (shown.isNotEmpty()) item {
            SectionTitle(if (historical) "Топ-7 (архив)" else "Топ-7 · лучшие стратегии")
            Text("Приоритет — реальные видео-проверки и повторяемость, затем число узлов и скорость. Архив не подтверждает текущую сеть.",
                style=MaterialTheme.typography.bodySmall,color=MaterialTheme.colorScheme.onSurfaceVariant)
        }
        items(shown, key = { it.line + it.full }) { s ->
            val receipt=receipts[s.line]
            val award=DpiVideoAwards.rank(s,receipt,freshSearch)
            SoftCard {
                DpiAwardBadge(award,receipt,shown.indexOf(s)+1)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("${s.ok} / ${s.total}", style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f), color = if (s.rate >= 0.8 && s.controlOk) tones.good else if (s.rate > 0) tones.warn else tones.bad)
                    if (s.avgMs > 0) Text("${s.avgMs} мс", style = MaterialTheme.typography.bodySmall)
                    if (s.qualified) Pill("${s.rounds} прогона", tones.good, MaterialTheme.colorScheme.surfaceContainerHigh, Modifier.padding(start = 8.dp))
                    else if (!s.full) Pill("1 контроль", MaterialTheme.colorScheme.onSurfaceVariant, MaterialTheme.colorScheme.surfaceContainerHigh, Modifier.padding(start = 8.dp))
                    if (!s.controlOk) Pill("контроль не пройден", tones.bad, tones.badSoft, Modifier.padding(start = 8.dp))
                }
                Text(s.line, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace, modifier = Modifier.padding(vertical = 6.dp), maxLines = 4, overflow = TextOverflow.Ellipsis)
                if (s.note.isNotBlank()) Text(s.note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (s.failed.isNotEmpty()) Text("Не подтверждены:\n" + s.failed.take(4).joinToString("\n") + if (s.failed.size > 4) "\n…" else "", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 6.dp)) {
                    Button({ vm.applyResult(s) }, enabled = !vm.searching && !vm.applyingStrategy && !vm.videoTesting && s.controlOk) { Text(if (s.qualified && currentEvidence && !historical) { if (vm.cfg.isVpn) "Применить и включить VPN" else "Применить и запустить SOCKS5" } else "Проверить и применить") }
                    OutlinedButton({ copyText(context, s.line) }) { Text("Копировать") }
                }
                if(youtubeSelected) OutlinedButton(onClick={vm.testVideo(s){videoLauncher.launch(it)}},
                    enabled=!vm.searching && !vm.applyingStrategy && !vm.videoTesting,
                    modifier=Modifier.fillMaxWidth()) { Text(if(vm.videoTesting) "Видео-тест выполняется…" else "Проверить два ролика") }
            }
        }
        if (rejected.isNotEmpty()) {
            item {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.weight(1f)) { SectionTitle("Отсеяно: ${rejected.size}") }
                    if (shown.isNotEmpty() || rejected.size > 6) TextButton({ showAllRejected = !showAllRejected }) {
                        Text(if (showAllRejected) "Свернуть" else "Все проверки")
                    }
                }
            }
            items(if (showAllRejected) rejected else if(shown.isEmpty())rejected.take(6) else emptyList(), key = { "rejected:" + it.line }) { score ->
                DpiRejectedCheck(score)
            }
        }
    }
}

@Composable
internal fun DpiAwardBadge(award:Int,receipt:DpiVideoReceipt?,rank:Int) {
    val label=when(award) {
        3 -> "🥇 Видео · 2/2 стабильно"
        2 -> "🥈 Видео · ${receipt?.clips ?: 0}/2"
        1 -> "🥉 Сеть · 3 прогона"
        else -> "№ $rank · кандидат"
    }
    Pill(label,if(award>0)tones.good else MaterialTheme.colorScheme.onSurfaceVariant,MaterialTheme.colorScheme.surfaceContainerHigh)
    if(receipt!=null && receipt.clips>0) Text("Плеер: ${receipt.playedMs/1000} с · CDN: ${receipt.bytes/1024} КБ · стабильно ${receipt.stable}/2",
        style=MaterialTheme.typography.bodySmall)
}

@Composable
internal fun DpiSearchStatus(progress: SearchProgress) {
    SoftCard {
        Text(if (progress.finished) {
            if (progress.verified) "Подбор завершён" else "Результат проверки"
        } else progress.phase, style = MaterialTheme.typography.titleSmall)
        if (progress.running) {
            if (progress.total > 0) LinearProgressIndicator(progress = { (progress.done.toFloat() / progress.total).coerceIn(0f, 1f) }, Modifier.fillMaxWidth().padding(vertical = 6.dp))
            else LinearProgressIndicator(Modifier.fillMaxWidth().padding(vertical = 6.dp))
            if (progress.total > 0) Text("${progress.done} / ${progress.total}", style = MaterialTheme.typography.bodySmall)
        }
        if (progress.checked > 0 || progress.preExcluded > 0) {
            Text("Проверено: ${progress.checked} · Прошли: ${progress.accepted}", style = MaterialTheme.typography.titleSmall)
            Text("Отказ контроля/запуска: ${progress.failedControl} · Нет результата: ${progress.noTarget}",
                style = MaterialTheme.typography.bodySmall, color = tones.warn)
            if (progress.preExcluded > 0) Text("Исключено до запуска: ${progress.preExcluded}", style = MaterialTheme.typography.bodySmall)
        }
        if (progress.ownVpn) Text("Текущий VPN не изменяется. Автозапуск выключен на время подбора.", style = MaterialTheme.typography.bodySmall)
        if (progress.message.isNotBlank()) Text(progress.message, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (progress.baselineControls.isNotEmpty()) {
            Text("Контроль без DPI", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 6.dp))
            progress.baselineControls.forEach { Text(it, style = MaterialTheme.typography.bodySmall) }
        }
    }
}

@Composable
internal fun DpiRejectedCheck(score: StrategyScore) {
    SoftCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(if (score.controlUncertain) "Контроль не подтверждён — повторная проверка"
                else if (!score.controlOk) "Не прошла контроль / запуск" else "Не подтверждён доступ к целевым узлам",
                style = MaterialTheme.typography.titleSmall, color = tones.warn, modifier = Modifier.weight(1f))
            if (score.avgMs > 0) Text("${score.avgMs} мс", style = MaterialTheme.typography.bodySmall)
        }
        Text(score.line, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace,
            modifier = Modifier.padding(vertical = 4.dp), maxLines = 3, overflow = TextOverflow.Ellipsis)
        Text(if (score.targetChecked > 0) "Целевые узлы: ${score.ok} / ${score.total}"
            else "Целевые узлы не проверялись", style = MaterialTheme.typography.bodySmall)
        if (score.note.isNotBlank()) Text(score.note, style = MaterialTheme.typography.bodySmall)
        if (score.failed.isNotEmpty()) Text(score.failed.take(4).joinToString("\n"), style = MaterialTheme.typography.bodySmall)
        Text("Не доступна для применения", style = MaterialTheme.typography.labelSmall, color = tones.warn)
    }
}

@Composable
private fun StrategyTab(vm: DpiViewModel, state: DpiState) {
    val cfg = vm.cfg
    var raw by remember(cfg.line) { mutableStateOf(cfg.line) }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SoftCard {
            Text("Стратегия", style = MaterialTheme.typography.titleMedium)
            Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                FilterChip(!cfg.useSimple, { vm.update(cfg.copy(useSimple = false)) }, label = { Text("Командная строка") })
                FilterChip(cfg.useSimple, { vm.update(cfg.copy(useSimple = true)) }, label = { Text("Конструктор") })
            }
            if (!cfg.useSimple) {
                OutlinedTextField(raw, { raw = it; if (DpiArgs.looksValid(it) == null) vm.update(vm.cfg.copy(line = it)) }, Modifier.fillMaxWidth().padding(top = 8.dp),
                    label = { Text("Ключи byedpi") }, minLines = 2, maxLines = 6, textStyle = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                    supportingText = { Text(DpiArgs.looksValid(raw) ?: "{sni} — поддельный SNI, например -n {sni}. Ключи -i/-p/-D/-w задаёт приложение.") }, isError = DpiArgs.looksValid(raw) != null)
                if (vm.cfg.history.isNotEmpty()) {
                    Text("Недавние", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 8.dp))
                    vm.cfg.history.take(5).forEach { h -> Text(h, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace, maxLines = 2, overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.fillMaxWidth().clickable { vm.applyLine(h) }.padding(vertical = 4.dp)) }
                }
            } else SimpleBuilder(vm)
            Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton({ vm.validateLine() }, Modifier.weight(1f).height(38.dp), contentPadding = PaddingValues(horizontal = 8.dp)) { Text("Проверить строку") }
                Button({ vm.restartNow() }, Modifier.weight(1f).height(38.dp), enabled = !vm.applyingStrategy, contentPadding = PaddingValues(horizontal = 8.dp)) { Text("Применить сейчас") }
            }
            if (vm.note.isNotBlank()) Text(vm.note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.primary, modifier = Modifier.padding(top = 6.dp))
            dpiStrategyRuntimeMessage(state)?.takeIf { it != vm.note }?.let { message ->
                Text(message, style = MaterialTheme.typography.bodySmall, color = if (state.phase == DpiPhase.ERROR)
                    MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary, modifier = Modifier.padding(top = 6.dp))
            }
            Text("Итог: ${cfg.effectiveLine()}", style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 8.dp))
        }
        SoftCard {
            Text("Дополнительные параметры", style = MaterialTheme.typography.titleMedium)
            var portDraft by remember(cfg.port) { mutableStateOf(cfg.port.toString()) }
            if (!cfg.isVpn) OutlinedTextField(portDraft, { v -> portDraft = v.filter(Char::isDigit).take(5); portDraft.toIntOrNull()?.let { if (it in 1024..65535) vm.update(cfg.copy(port = it)) } },
                Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("Порт SOCKS5") }, singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                isError = (portDraft.toIntOrNull() ?: 0) !in 1024..65535,
                supportingText = { Text("По умолчанию 1080. При конфликте приложение выберет свободный порт.") })
            else Text("В VPN-режиме локальный порт назначается автоматически.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedTextField(cfg.sni, { vm.update(cfg.copy(sni = it.trim())) }, Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("Поддельный SNI ({sni})") }, singleLine = true)
            SwitchLine("DNS текущей сети", "Для мобильных сетей. Изменение DNS/IPv6 в VPN требует остановки и повторного запуска.", cfg.dnsAuto) { vm.update(cfg.copy(dnsAuto = it)) }
            if (!cfg.dnsAuto) OutlinedTextField(cfg.dns, { vm.update(cfg.copy(dns = it.trim())) }, Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("DNS в VPN") }, singleLine = true)
            SwitchLine("IPv6 в VPN", "Выключено: IPv6-трафик выбранных приложений блокируется системой", cfg.ipv6) { vm.update(cfg.copy(ipv6 = it)) }
            if (cfg.isVpn) SwitchLine("TCP fallback (UDP/443)", "Для YouTube: QUIC-пакеты UDP/443 не выходят из DPI VPN, DNS и другой UDP сохранены. Изменение требует перезапуска шлюза.", cfg.tcpFallback) { vm.update(cfg.copy(tcpFallback = it)) }
            SwitchLine("Применять только к доменам из списка", "Остальной трафик идёт без изменений", cfg.hostsOnly) { vm.update(cfg.copy(hostsOnly = it)) }
            if (cfg.hostsOnly) OutlinedTextField(cfg.hosts, { vm.update(cfg.copy(hosts = it)) }, Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("Домены через пробел") }, minLines = 2, maxLines = 6)
        }
    }
}

@Composable
private fun SimpleBuilder(vm: DpiViewModel) {
    val s = vm.cfg.simple
    fun set(n: DpiSimple) = vm.update(vm.cfg.copy(simple = n))
    Column {
        Text("Метод", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 8.dp))
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            DpiSimple.Method.values().forEach { m -> FilterChip(s.method == m, { set(s.copy(method = m)) }, label = { Text(m.title) }) }
        }
        if (s.method != DpiSimple.Method.NONE) {
            Text("Позиция разреза: ${s.position}", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 8.dp))
            AppSlider(s.position.toFloat(), { set(s.copy(position = it.toInt())) }, valueRange = 1f..30f)
            SwitchLine("Отсчёт от SNI/Host", "Позиция считается от имени сайта в запросе", s.atHost) { set(s.copy(atHost = it)) }
        }
        if (s.method == DpiSimple.Method.FAKE) {
            Text("TTL поддельного пакета: ${s.fakeTtl}", style = MaterialTheme.typography.labelMedium)
            AppSlider(s.fakeTtl.toFloat(), { set(s.copy(fakeTtl = it.toInt())) }, valueRange = 1f..20f)
            OutlinedTextField(s.fakeSni, { set(s.copy(fakeSni = it)) }, Modifier.fillMaxWidth(), label = { Text("Поддельный SNI") }, singleLine = true)
        }
        SwitchLine("Разделить TLS-запись", "Делит ClientHello на две записи", s.tlsRecord) { set(s.copy(tlsRecord = it)) }
        if (s.tlsRecord) {
            Text("Позиция TLS-разреза: ${s.tlsRecordPosition}", style = MaterialTheme.typography.labelMedium)
            AppSlider(s.tlsRecordPosition.toFloat(), { set(s.copy(tlsRecordPosition = it.toInt())) }, valueRange = 1f..30f)
        }
        SwitchLine("HTTPS (TLS)", "Применять к защищённому трафику", s.desyncHttps) { set(s.copy(desyncHttps = it)) }
        SwitchLine("HTTP", "Применять к обычному HTTP", s.desyncHttp) { set(s.copy(desyncHttp = it)) }
        SwitchLine("Host: смешанный регистр", "hOsT вместо Host", s.httpMixedCaseHost) { set(s.copy(httpMixedCaseHost = it)) }
        SwitchLine("Домен: смешанный регистр", "ExAmPlE.cOm", s.httpMixedCaseDomain) { set(s.copy(httpMixedCaseDomain = it)) }
        SwitchLine("Убрать пробел после Host:", "Host:example.com", s.httpRemoveSpace) { set(s.copy(httpRemoveSpace = it)) }
        SwitchLine("TCP Fast Open", "Первый пакет вместе с SYN", s.tfo) { set(s.copy(tfo = it)) }
        SwitchLine("Игнорировать SACK", "Заставляет ядро переотправить данные", s.dropSack) { set(s.copy(dropSack = it)) }
    }
}

@Composable
private fun AppsTab(vm: DpiViewModel) {
    var query by remember { mutableStateOf("") }
    var showSystem by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) { vm.loadApps() }
    val cfg = vm.cfg
    val ctx = LocalContext.current
    val list = vm.apps.filter { (showSystem || !it.system || it.pkg in cfg.apps) && (query.isBlank() || it.label.contains(query, true) || it.pkg.contains(query, true)) }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
        item {
            SoftCard {
                Text("Приложения", style = MaterialTheme.typography.titleMedium)
                Text(
                    when (cfg.mode) {
                        "vpn_only" -> "Режим «VPN: только выбранные» — через обход пойдут только отмеченные приложения."
                        "vpn_except" -> "Режим «VPN: все, кроме выбранных» — отмеченные приложения идут напрямую."
                        "vpn_all" -> "Режим «VPN: все приложения» — список не используется."
                        else -> "В режиме прокси список не используется: без VPN система не может направить приложение в прокси. Выберите режим VPN на вкладке «Старт»."
                    }, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 2.dp, bottom = 8.dp),
                )
                OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), label = { Text("Поиск") }, singleLine = true)
                SwitchLine("Показывать системные", "", showSystem) { showSystem = it }
                Text("Отмечено: ${cfg.apps.size}", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 4.dp))
            }
            Spacer(Modifier.height(8.dp))
        }
        if (vm.appsLoading) item { LinearProgressIndicator(Modifier.fillMaxWidth()) }
        items(list, key = { it.pkg }) { a ->
            val icon = remember(a.pkg) { try { ctx.packageManager.getApplicationIcon(a.pkg).toBitmap(72, 72).asImageBitmap() } catch (e: Exception) { null } }
            Row(Modifier.fillMaxWidth().clickable { vm.toggleApp(a.pkg) }.padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                if (icon != null) Image(icon, null, Modifier.size(36.dp)) else Spacer(Modifier.size(36.dp))
                Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
                    Text(a.label, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(a.pkg, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Checkbox(a.pkg in cfg.apps, { vm.toggleApp(a.pkg) })
            }
        }
    }
}

@Composable
private fun LogTab(state: DpiState) {
    val context = LocalContext.current
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SoftCard {
            Text("Журнал byedpi", style = MaterialTheme.typography.titleMedium)
            val text = state.log.joinToString("\n").ifBlank { "Пока пусто. Движок пишет сюда только ошибки." }
            MonoBlock(text, Modifier.padding(top = 8.dp))
            OutlinedButton({ copyText(context, text) }, Modifier.padding(top = 8.dp)) { Text("Копировать") }
            Text("Файл движка: " + (DpiEngine.binary(context)?.name ?: "не найден") + " · перезапусков: ${state.restarts}", style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 8.dp))
        }
    }
}
