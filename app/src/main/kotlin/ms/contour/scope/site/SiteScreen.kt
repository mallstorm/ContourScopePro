@file:OptIn(ExperimentalLayoutApi::class, ExperimentalMaterial3Api::class)

package ms.contour.scope.site

import ms.contour.scope.nav.AppState
import ms.contour.scope.design.ActionRow
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.AppSlider
import ms.contour.scope.design.BigField
import ms.contour.scope.design.CompactTitle
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.InfoRow
import ms.contour.scope.design.LoadingCard
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.ScoreRing
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.TechDetails
import ms.contour.scope.design.scoreColor
import ms.contour.scope.design.shareText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import ms.contour.scope.design.whenText
import androidx.compose.material.icons.rounded.ExpandMore
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.DropdownMenu
import android.Manifest
import android.content.Intent
import android.net.Uri
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.core.ReportLog
import ms.contour.scope.core.writeDocument
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

@Composable
fun SiteScreen(state: AppState, vm: SiteViewModel = viewModel()) {
    val archiveContext=LocalContext.current
    LaunchedEffect(state.siteReportRequest) {
        state.siteReportRequest?.let{ref ->
            state.siteReportRequest=null
            if(!vm.openArchived(ref))toast(archiveContext,if(vm.running)"Сначала завершите текущую проверку" else "Сохранённый отчёт больше недоступен")
        }
    }
    LaunchedEffect(state.siteCrawlRequest) {
        state.siteCrawlRequest?.let { full ->
            state.siteCrawlRequest = null
            if (!vm.running) {
                vm.clear()
                vm.fullCrawl = full
            }
        }
    }
    LaunchedEffect(state.siteRequest) {
        state.siteRequest?.let { request -> state.siteRequest = null; vm.input = request; vm.run(request) }
    }
    BackHandler(enabled = vm.report != null || vm.running) { if (vm.running) vm.cancel() else vm.clear() }
    val report = vm.report
    Column(Modifier.fillMaxSize()) {
        if (report == null && !vm.running) ms.contour.scope.uce.RouteBar(ms.contour.scope.uce.RoutedArea.SITE)
        if (report == null) Start(vm, state) else ReportView(vm, report, state)
    }
}

@Composable
private fun Start(vm: SiteViewModel, state: AppState) {
    AppHeader("Сайты и SEO", "Аудит, метрики и мониторинг") { }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp).padding(top = 8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            BigField(vm.input, { vm.input = it }, "Адрес сайта, например example.com", modifier = Modifier.weight(1f), leading = Icons.Rounded.Language, onGo = { vm.run() })
            Button(onClick = { vm.run() }, enabled = !vm.running && vm.input.isNotBlank(), contentPadding = PaddingValues(horizontal = 12.dp), modifier = Modifier.height(40.dp)) {
                Icon(Icons.Rounded.PlayArrow, null, Modifier.size(18.dp)); Spacer(Modifier.width(2.dp)); Text("Проверить")
            }
        }
        Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            MiniChip("⚡ Быстрый аудит", !vm.fullCrawl) { vm.fullCrawl = false }
            MiniChip("Полный обход", vm.fullCrawl) { vm.fullCrawl = true }
            MiniChip("Метрики", false) { state.openRoute("metrics", targets = vm.input.trim().ifEmpty { null }) }
            MiniChip("Пакетная проверка", false) { state.openRoute("batch") }
        }
        AnimatedVisibility(vm.fullCrawl) {
            Column {
                Text("До ${vm.maxPages.coerceAtMost(100)} страниц HTML · без JavaScript · robots.txt", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                AppSlider(value = vm.maxPages.toFloat(), onValueChange = { vm.maxPages = it.toInt() }, valueRange = 5f..100f)
            }
        }
        if (vm.running) LoadingCard(vm.stage, vm.stageDetail, onCancel = { vm.cancel() })
        if (vm.history.isNotEmpty()) {
            CompactTitle("Вы проверяли")
            LazyColumn(
                Modifier.weight(1f).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(MaterialTheme.colorScheme.surfaceContainerLowest),
                contentPadding = PaddingValues(4.dp)
            ) {
                itemsIndexed(vm.history) { index, item ->
                    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable(enabled = !vm.running) { vm.fullCrawl = item.full; vm.run(item.target) }.padding(horizontal = 8.dp, vertical = 5.dp), verticalAlignment = Alignment.CenterVertically) {
                        ScoreRing(item.score, size = 34.dp, stroke = 4.dp)
                        Spacer(Modifier.width(10.dp))
                        Column(Modifier.weight(1f)) {
                            Text(item.host, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(whenText(item.time) + if (item.full) " · весь сайт" else "", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        if (vm.monitored.contains(item.target)) Icon(Icons.Rounded.NotificationsActive, "Под наблюдением", tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(16.dp))
                    }
                    if (index < vm.history.size - 1) HorizontalDivider(Modifier.padding(start = 52.dp, end = 12.dp), color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f))
                }
            }
        } else if (!vm.running) {
            EmptyState(Icons.Rounded.TravelExplore, "Узнайте, как дела у сайта", "Введите адрес — через несколько секунд покажем оценку и что стоит поправить в первую очередь.")
        }
    }
}

@Composable
private fun ColumnScope.ReportView(vm: SiteViewModel, r: Report, state: AppState) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    fun save(uri: Uri, format: String, generate: () -> ByteArray) {
        scope.launch {
            try {
                val bytes = withContext(Dispatchers.Default) { generate() }
                context.writeDocument(uri, bytes)
                withContext(Dispatchers.IO) {
                    ReportLog.add(context, "contour-${r.host}.${format.lowercase(Locale.ROOT)}", "SEO-аудит (${r.host})", format, bytes.size.toLong(), keepUri(context, uri))
                }
                toast(context, "Отчёт сохранён")
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { toast(context, "Не удалось сохранить отчёт") }
        }
    }
    val saveHtml = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/html")) { uri ->
        if (uri != null) save(uri, "HTML") { SiteReportBuilder.toHtml(r).toByteArray() }
    }
    val savePdf = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        if (uri != null) save(uri, "PDF") {
            java.io.ByteArrayOutputStream().apply { SitePdf.write(r, this) }.toByteArray()
        }
    }
    val askNotifications = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { }
    var detail by androidx.compose.runtime.saveable.rememberSaveable(r.target, r.timestamp) { mutableStateOf(false) }
    val shown = r.sections.filter { it.checks.isNotEmpty() }
    var tab by androidx.compose.runtime.saveable.rememberSaveable(r.target, r.timestamp) { mutableIntStateOf(0) }
    BackHandler(enabled = detail) { detail = false }
    if (!detail) {
        SiteDashboard(vm, r, state, onDetails = { key -> tab = if (key == null) 0 else (shown.indexOfFirst { it.key == key } + 1).coerceAtLeast(0); detail = true }, onSavePdf = { savePdf.launch("contour-${r.host}.pdf") }, onSaveHtml = { saveHtml.launch("contour-${r.host}.html") })
        return
    }
    LaunchedEffect(r.target) { vm.loadWatchChanges(r.target) }
    val titles = listOf("Итог") + shown.map { it.title } + "Мониторинг" + "Действия"
    val icons = listOf<ImageVector>(Icons.Rounded.Dashboard) + shown.map { sectionIcon(it.key) } + Icons.Rounded.NotificationsActive + Icons.Rounded.Bolt

    val onHeader = tones.onHeader
    AppHeader(r.host.ifEmpty { "Отчёт" }, "Оценка ${r.grade} · ${whenText(r.timestamp)}", onBack = { detail = false }, actions = {
        IconButton(onClick = { vm.run(r.target) }) { Icon(Icons.Rounded.Refresh, "Проверить снова", tint = onHeader) }
        IconButton(onClick = { shareText(context, SiteReportBuilder.toText(r), "Отчёт: ${r.host}") }) { Icon(Icons.Rounded.Share, "Поделиться", tint = onHeader) }
    }) {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(bottom = 8.dp)) {
            ScoreRing(r.score, size = 60.dp, stroke = 7.dp, onColor = onHeader)
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f)) {
                Text(r.headline, color = onHeader, style = MaterialTheme.typography.titleMedium)
                val d = r.delta
                Text(
                    when { d == null -> "Первая проверка"; d > 0 -> "▲ +$d с прошлой проверки"; d < 0 -> "▼ $d с прошлой проверки"; else -> "Без изменений с прошлой проверки" },
                    color = onHeader.copy(alpha = 0.85f), style = MaterialTheme.typography.bodySmall
                )
            }
        }
        var sectionMenu by remember { mutableStateOf(false) }
        Box {
            Row(Modifier.clip(RoundedCornerShape(50)).background(onHeader.copy(alpha = 0.18f)).clickable { sectionMenu = true }.padding(horizontal = 14.dp, vertical = 9.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(icons[tab.coerceIn(0, icons.lastIndex)], null, tint = onHeader, modifier = Modifier.size(18.dp))
                Spacer(Modifier.width(8.dp))
                Text(titles[tab.coerceIn(0, titles.lastIndex)], color = onHeader, style = MaterialTheme.typography.titleSmall)
                Spacer(Modifier.width(6.dp))
                Icon(Icons.Rounded.ExpandMore, null, tint = onHeader, modifier = Modifier.size(20.dp))
            }
            DropdownMenu(expanded = sectionMenu, onDismissRequest = { sectionMenu = false }) {
                titles.forEachIndexed { i, title -> DropdownMenuItem(text = { Text(title) }, leadingIcon = { Icon(icons[i], null) }, onClick = { tab = i; sectionMenu = false }) }
            }
        }
    }
    if (vm.running) Box(Modifier.padding(16.dp, 10.dp, 16.dp, 0.dp)) { LoadingCard(vm.stage, vm.stageDetail, onCancel = { vm.cancel() }) }

    val listModifier = Modifier.weight(1f).fillMaxWidth()
    val padding = PaddingValues(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 12.dp)
    when {
        tab == 0 -> LazyColumn(listModifier, contentPadding = padding, verticalArrangement = Arrangement.spacedBy(10.dp)) {
            val scored = r.sections.filter { it.weight > 0 && it.checks.isNotEmpty() }
            if (scored.isNotEmpty()) item {
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (s in scored) Pill("${s.title} ${s.score}", scoreColor(s.score), MaterialTheme.colorScheme.surfaceContainerLowest, icon = sectionIcon(s.key))
                }
            }
            val tasks = r.tasks
            if (tasks.isNotEmpty()) {
                item { CompactTitle("Что сделать в первую очередь") }
                itemsIndexed(tasks) { index, (section, check) ->
                    SoftCard(padding = 12.dp) {
                        Row(verticalAlignment = Alignment.Top) {
                            val c = if (check.level == Level.BAD) tones.bad else tones.warn
                            Box(Modifier.size(26.dp).clip(RoundedCornerShape(9.dp)).background(if (check.level == Level.BAD) tones.badSoft else tones.warnSoft), contentAlignment = Alignment.Center) {
                                Text("${index + 1}", color = c, fontWeight = FontWeight.Bold, style = MaterialTheme.typography.labelLarge)
                            }
                            Spacer(Modifier.width(12.dp))
                            Column(Modifier.weight(1f)) {
                                Text(check.title, style = MaterialTheme.typography.titleSmall)
                                if (check.fix.isNotEmpty()) Text(check.fix, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                                Text(section.title, style = MaterialTheme.typography.labelSmall, color = c)
                            }
                        }
                    }
                }
            } else if (r.reachable) item {
                SoftCard(color = tones.goodSoft) { Row(verticalAlignment = Alignment.CenterVertically) { Icon(Icons.Rounded.Verified, null, tint = tones.good); Spacer(Modifier.width(10.dp)); Text("Серьёзных замечаний нет. Так держать!") } }
            }
            if (r.facts.isNotEmpty()) {
                item { CompactTitle("Коротко о сайте") }
                item { SoftCard { for ((k, v) in r.facts) InfoRow(k, v) } }
            }
        }
        tab in 1..shown.size -> {
            val s = shown[tab - 1]
            val order = s.checks.sortedBy { when (it.level) { Level.BAD -> 0; Level.WARN -> 1; Level.GOOD -> 2; Level.INFO -> 3 } }
            LazyColumn(listModifier, contentPadding = padding, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                item {
                    val color = if (s.weight > 0) scoreColor(s.score) else tones.info
                    SoftCard(padding = 12.dp) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text(if (s.weight > 0) s.verdict else "Найдено: ${s.checks.size}", style = MaterialTheme.typography.titleSmall)
                                if (s.weight > 0) LinearProgressIndicator(progress = { s.score / 100f }, modifier = Modifier.fillMaxWidth().padding(top = 8.dp).height(6.dp).clip(RoundedCornerShape(3.dp)), color = color, trackColor = MaterialTheme.colorScheme.surfaceContainerHigh)
                            }
                            if (s.weight > 0) { Spacer(Modifier.width(12.dp)); Text("${s.score}", style = MaterialTheme.typography.titleLarge, color = color) }
                        }
                    }
                }
                items(order) { c -> SoftCard(padding = 10.dp) { CheckRow(c) } }
            }
        }
        tab == shown.size + 1 -> {
            val monitored = vm.monitored.contains(r.target)
            var interval by remember(r.target) { mutableIntStateOf(SiteMonitor.interval(context, r.target)) }
            var history by remember(r.target, monitored) { mutableStateOf(SiteMonitor.history(context, r.target)) }
            LazyColumn(listModifier, contentPadding = padding, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                item {
                    SoftCard(padding = 6.dp) {
                        ActionRow(if (monitored) Icons.Rounded.NotificationsActive else Icons.Rounded.NotificationsNone,
                            if (monitored) "Наблюдение включено" else "Следить за сайтом",
                            if (monitored) "Сообщим, если сайт упадёт или сертификат начнёт истекать. Нажмите, чтобы выключить." else "Фоновые проверки и уведомления о проблемах") {
                            if (!monitored && Build.VERSION.SDK_INT >= 33) askNotifications.launch(Manifest.permission.POST_NOTIFICATIONS)
                            vm.toggleMonitor(r.target)
                        }
                        if (monitored) ActionRow(Icons.Rounded.Rule,
                            if (vm.watchChanges) "Следим за изменениями страницы" else "Сообщать об изменениях страницы",
                            "Сравниваем текст страницы при каждой плановой проверке") { vm.toggleWatchChanges(r.target) }
                    }
                }
                if (monitored) {
                    item {
                        SoftCard(padding = 12.dp) {
                            Text("Как часто проверять", style = MaterialTheme.typography.titleSmall)
                            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 6.dp)) {
                                for ((minutes, label) in SiteMonitor.INTERVALS) FilterChip(selected = interval == minutes, onClick = { interval = minutes; SiteMonitor.setInterval(context, r.target, minutes) }, label = { Text(label) })
                            }
                            Text("Интервал ориентировочный. Android может отложить проверку в режиме сна или экономии заряда, либо если нет сети.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 6.dp))
                        }
                    }
                    item { MonitorRuleCard(context, r.target) }
                    item { CompactTitle("История проверок", action = "Обновить") { history = SiteMonitor.history(context, r.target) } }
                    if (history.isEmpty()) item { Text("Записей пока нет — первая появится после очередной фоновой проверки.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant) }
                    items(history) { e ->
                        SoftCard(padding = 10.dp) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Icon(if (e.pageStatus.available) Icons.Rounded.CheckCircle else Icons.Rounded.Cancel, null, tint = if (e.pageStatus.available) tones.good else tones.bad, modifier = Modifier.size(22.dp))
                                Spacer(Modifier.width(10.dp))
                                Column(Modifier.weight(1f)) {
                                    Text(whenText(e.time), style = MaterialTheme.typography.titleSmall)
                                    Text(e.statusLabel + (if (e.code > 0) " · код ${e.code}" else "") + " · ответ ${SiteReportBuilder.fmtMs(e.ms)}" + (if (e.certDays >= 0) " · сертификат ${e.certDays} дн." else ""),
                                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                                }
                            }
                        }
                    }
                }
            }
        }
        else -> LazyColumn(listModifier, contentPadding = padding, verticalArrangement = Arrangement.spacedBy(2.dp)) {
            item {
                SoftCard(padding = 6.dp) {
                    ActionRow(Icons.Rounded.Download, "Сохранить отчёт HTML", "Файл можно отправить клиенту или коллеге") { saveHtml.launch("contour-${r.host}.html") }
                    ActionRow(Icons.Rounded.PictureAsPdf, "Сохранить отчёт PDF", "Страницы A4 для печати и пересылки") { savePdf.launch("contour-${r.host}.pdf") }
                    ActionRow(Icons.Rounded.Dns, "Проверить список сайтов", "Пакетная проверка нескольких доменов сразу") { state.openRoute("batch") }
                    if (r.host.isNotEmpty()) ActionRow(Icons.Rounded.Public, "Где размещён сайт", "Провайдер, страна и сеть сервера") { state.ipRequest = r.host; state.openRoute("ip") }
                    ActionRow(Icons.Rounded.QueryStats, "Метрики поиска", "Скорость по Google, показы и клики, ИКС Яндекса") { state.openRoute("metrics", 0, r.target) }
                    ActionRow(Icons.Rounded.OpenInNew, "Открыть сайт", r.target) {
                        try { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(SiteExtras.normalize(r.target)))) } catch (e: Exception) { }
                    }
                }
            }
        }
    }
}

@Composable
private fun MonitorRuleCard(context: android.content.Context, target: String) {
    var saved by remember(target) { mutableStateOf(SiteMonitor.rule(context, target)) }
    var code by remember(target) { mutableStateOf(saved.expectedCode?.toString().orEmpty()) }
    var marker by remember(target) { mutableStateOf(saved.marker) }
    val draft = SiteMonitorRule.parse(code, marker)

    SoftCard(padding = 12.dp) {
        Text("Критерии доступности", style = MaterialTheme.typography.titleSmall)
        OutlinedTextField(
            value = code, onValueChange = { if (it.length <= 3) code = it },
            label = { Text("Ожидаемый код HTTP") }, placeholder = { Text("Любой 2xx") }, singleLine = true,
            isError = code.isNotBlank() && SiteMonitorRule.parse(code, "") == null,
            keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(keyboardType = androidx.compose.ui.text.input.KeyboardType.Number),
            modifier = Modifier.fillMaxWidth().padding(top = 6.dp)
        )
        OutlinedTextField(
            value = marker, onValueChange = { if (it.length <= SiteMonitorRule.MAX_MARKER_LENGTH) marker = it },
            label = { Text("Метка в теле ответа · необязательно") }, singleLine = true,
            isError = SiteMonitorRule.parse("", marker) == null,
            modifier = Modifier.fillMaxWidth().padding(top = 6.dp)
        )
        Text("Код 200–299. Метка ищется буквально, с учётом регистра, в загруженной части ответа без выполнения JavaScript. Не вводите пароли или ключи.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(vertical = 6.dp))
        Button(enabled = draft != null && draft != saved, onClick = {
            if (draft != null) {
                SiteMonitor.setRule(context, target, draft)
                saved = draft
                code = draft.expectedCode?.toString().orEmpty()
                marker = draft.marker
                toast(context, "Критерии сохранены для следующей проверки")
            }
        }) { Text("Сохранить критерии") }
    }
}

@Composable
private fun ActionRow(icon: ImageVector, title: String, text: String, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(16.dp)).clickable(onClick = onClick).padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
        IconBadge(icon, MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.primaryContainer, 40.dp)
        Spacer(Modifier.width(14.dp))
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleSmall)
            Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
    }
}

private fun sectionIcon(key: String): ImageVector = when (key) {
    "availability" -> Icons.Rounded.CheckCircle; "speed" -> Icons.Rounded.Speed; "seo" -> Icons.Rounded.Search
    "security" -> Icons.Rounded.Lock; "domain" -> Icons.Rounded.Dns; "links" -> Icons.Rounded.Link; else -> Icons.Rounded.Category
}

@Composable
private fun CheckRow(c: Check) {
    val (icon, color) = when (c.level) {
        Level.GOOD -> Icons.Rounded.CheckCircle to tones.good
        Level.WARN -> Icons.Rounded.Warning to tones.warn
        Level.BAD -> Icons.Rounded.Cancel to tones.bad
        Level.INFO -> Icons.Rounded.Info to tones.info
    }
    Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.Top) {
        Icon(icon, null, tint = color, modifier = Modifier.size(22.dp).padding(top = 1.dp))
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text(c.title, style = MaterialTheme.typography.titleSmall)
            if (c.text.isNotEmpty()) Text(c.text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (c.fix.isNotEmpty() && c.level != Level.GOOD) {
                Row(Modifier.padding(top = 6.dp).clip(RoundedCornerShape(10.dp)).background(MaterialTheme.colorScheme.secondaryContainer.copy(alpha = 0.6f)).padding(horizontal = 10.dp, vertical = 6.dp)) {
                    Icon(Icons.Rounded.Lightbulb, null, tint = MaterialTheme.colorScheme.secondary, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(6.dp))
                    Text(c.fix, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSecondaryContainer)
                }
            }
            TechDetails(c.tech, Modifier.padding(top = 2.dp))
        }
    }
}


/** Запоминаем доступ к сохранённому файлу, чтобы позже открыть его из «Данных → Отчёты». */
private fun keepUri(context: android.content.Context, uri: Uri): String {
    try { context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION) } catch (e: Exception) { }
    return uri.toString()
}
