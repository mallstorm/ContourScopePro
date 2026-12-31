package ms.contour.scope.uce

import ms.contour.scope.design.SheetHeading
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Shield
import ms.contour.scope.design.ContourSheet
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

internal fun AppRoute.withBlocked(pkg: String, hosts: Collection<String>): AppRoute =
    withManualAds(pkg, manualAds(pkg) + hosts.mapNotNull(AppDomains::normalizeEndpoint))

/** Только правила и подтверждённые наблюдения выбранного Android-пакета. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun AdsSheet(card: AppRoute, live: Boolean, applied: AppRoute?, saving: Boolean, saveFailed: Boolean, onApply: () -> Unit, onDismiss: () -> Unit, onSave: (AppRoute) -> Unit) {
    val context = androidx.compose.ui.platform.LocalContext.current
    var selected by remember(card.id) { mutableStateOf(card.pkg) }
    val app = card.apps.firstOrNull { it.pkg == selected } ?: card.apps.first()
    val pkg = app.pkg
    val adScope = card.adScope(pkg)
    val confirmedUid by produceState<Pair<String, Boolean>?>(null, pkg) {
        val unique = withContext(Dispatchers.IO) {
            runCatching {
                val uid = context.packageManager.getPackageUid(pkg, 0)
                AppAdUidPolicy.uniquePackage(listOf(pkg), context.packageManager.getPackagesForUid(uid)?.toList()) == pkg
            }.getOrDefault(false)
        }
        value = pkg to unique
    }
    val checkingUid = confirmedUid?.first != pkg
    val uniqueUid = confirmedUid == (pkg to true)
    var picked by remember(adScope) { mutableStateOf(emptySet<String>()) }
    var all by remember(adScope) { mutableStateOf(false) }
    var ips by remember(adScope) { mutableStateOf(false) }
    var legacyOpen by remember(card.id) { mutableStateOf(false) }
    var confirmLegacy by remember(adScope) { mutableStateOf(false) }
    var confirmIp by remember(adScope) { mutableStateOf(false) }
    var confirmReset by remember(adScope) { mutableStateOf(false) }
    val manual = remember(card, pkg) { card.manualAds(pkg) }
    val effective = remember(card, pkg) { card.effectiveAds(pkg) }
    val activeRules = remember(applied, pkg) { applied?.takeIf { pkg in it.packages }?.effectiveAds(pkg) }
    val isApplied = live && uniqueUid && card.enabled && card.assigned && applied?.adScope(pkg) == adScope && activeRules == effective
    val journal by produceState(AppAdMenuProjection.empty(), adScope, effective) {
        withContext(Dispatchers.IO) { AppDomains.attach(context) }
        while (true) {
            val snapshot = withContext(Dispatchers.Default) { AppAdMenuProjection.build(adScope, effective, AppDomains.snapshot(adScope)) }
            value = snapshot
            delay(1500)
        }
    }
    // produceState may still hold a previous package/rule snapshot for one frame; never show it under the new selection.
    val loading = journal.scope != adScope || journal.rules != effective
    val projection = if (loading) AppAdMenuProjection.empty(adScope, effective) else journal
    val suspects = projection.suspects
    val others = projection.others
    val addresses = projection.addresses
    val remaining = (AppRoutes.MAX_SITES - manual.size).coerceAtLeast(0)
    val eligible = remember(picked, projection, remaining) { picked.filter { it in projection.selectable }.take(remaining) }
    fun savePicked() { if (eligible.isNotEmpty()) { onSave(card.withBlocked(pkg, eligible)); picked = emptySet() } }
    ContourSheet(onDismissRequest = onDismiss, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().fillMaxHeight(0.85f).padding(horizontal = 16.dp).padding(bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            SheetHeading("Реклама и слежка", app.label, Icons.Rounded.Shield, onDismiss)
            if (card.apps.size > 1) LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(card.apps, key = { it.pkg }) { entry ->
                    FilterChip(selected = pkg == entry.pkg, onClick = { selected = entry.pkg },
                        label = { Text(entry.label, maxLines = 1, overflow = TextOverflow.Ellipsis) })
                }
            }
            Text(when {
                checkingUid -> "Проверяю пакет приложения…"
                !uniqueUid -> "Android не выделил приложению отдельный UID. Раздельно наблюдать и блокировать его нельзя."
                saveFailed -> "Не удалось сохранить настройки. Повторите применение."
                saving -> "Сохраняю настройки…"
                !live -> "Маршрутизация выключена. Запустите её, откройте приложение и вернитесь сюда."
                !card.enabled || !card.assigned -> "Карточка выключена или не настроена."
                !isApplied -> "Настройки сохранены, но ещё не применены."
                else -> "Правила применены к этому приложению."
            }, style = MaterialTheme.typography.bodySmall,
                color = if (isApplied) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
            if (live && uniqueUid && card.enabled && card.assigned && !isApplied) {
                TextButton(onClick = onApply, modifier = Modifier.fillMaxWidth()) { Text("Применить маршруты") }
            }
            Button(onClick = {
                if (!android.provider.Settings.canDrawOverlays(context)) {
                    runCatching { context.startActivity(android.content.Intent(android.provider.Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                        android.net.Uri.parse("package:${context.packageName}"))) }
                        .onFailure { android.widget.Toast.makeText(context, "Откройте разрешение «Поверх других приложений» в настройках Android", android.widget.Toast.LENGTH_LONG).show() }
                } else if (adScope != null) {
                    runCatching {
                        AppRouteService.quickAd(context, card.id, adScope)
                        onDismiss()
                        context.packageManager.getLaunchIntentForPackage(pkg)?.let { context.startActivity(it) }
                    }.onFailure { android.widget.Toast.makeText(context, "Не удалось открыть быстрый блокировщик", android.widget.Toast.LENGTH_SHORT).show() }
                }
            }, enabled = isApplied && !saving && !saveFailed, modifier = Modifier.fillMaxWidth().height(48.dp)) { Text("Реклама сейчас · открыть плашку") }
            Text("В системном списке разрешите показ поверх приложений именно Контуру, не RUTUBE. Нажмите снова. В плашке отмечайте рекламу и обычное видео, ⓘ — сравнение. Только известные свежие рекламные домены блокируются; встроенная реклама может остаться.", style = MaterialTheme.typography.labelSmall)
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Известные рекламные сети", style = MaterialTheme.typography.titleSmall)
                    Text("Готовый список: ${AdDomains.knownAdRoots().size} доменов, включая поддомены.", style = MaterialTheme.typography.labelSmall)
                }
                Switch(checked = pkg in card.knownAdsByApp, onCheckedChange = { onSave(card.withKnownAds(pkg, it)); picked = emptySet() }, enabled = uniqueUid)
            }
            LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                if (card.blocked.isNotEmpty()) {
                    item {
                        Text("Старые общие правила (${card.blocked.size})", style = MaterialTheme.typography.titleSmall)
                        Text("Не относятся к отдельной игре. Перенесите к выбранному приложению, если список действительно его.", style = MaterialTheme.typography.bodySmall)
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                            TextButton(onClick = { legacyOpen = !legacyOpen }) { Text(if (legacyOpen) "Скрыть" else "Показать") }
                            TextButton(onClick = { confirmLegacy = true }, enabled = uniqueUid && (manual + card.blocked).distinct().size <= AppRoutes.MAX_SITES) { Text("Перенести к ${app.label}", maxLines = 1, overflow = TextOverflow.Ellipsis) }
                        }
                    }
                    if (legacyOpen) items(card.blocked, key = { "legacy:$it" }) { Text(it, style = MaterialTheme.typography.bodySmall) }
                }
                item {
                    Text("Ручные правила (${manual.size}) · всего ${effective.size}", Modifier.padding(top = 4.dp), style = MaterialTheme.typography.titleSmall)
                    Text(if (loading) "Загружаю журнал…" else "Наблюдалось узлов: ${projection.observed} · совпадают с правилами: ${projection.matching}. Это не счётчик заблокированных соединений.", style = MaterialTheme.typography.labelSmall)
                }
                items(manual, key = { "b:$it" }) { host ->
                    Row(Modifier.fillMaxWidth().heightIn(min = 40.dp), verticalAlignment = Alignment.CenterVertically) {
                        Text(host, Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium)
                        TextButton(onClick = { onSave(card.withManualAds(pkg, manual - host)) }, enabled = uniqueUid) { Text("Разрешить") }
                    }
                }
                item {
                    Text(if (loading) "Загружаю наблюдения…" else if (suspects.isEmpty()) "Новых рекламных узлов пока не видно" else "Похоже на рекламу и слежку (${suspects.size})",
                        Modifier.padding(top = 8.dp), style = MaterialTheme.typography.titleSmall)
                    Text("Учитываются видимые TLS, DNS и HTTP-имена только этого приложения. Системный DNS с общим владельцем не приписывается приложению.", style = MaterialTheme.typography.labelSmall)
                }
                items(suspects, key = { "s:${it.host}" }) { HostRow(it, it.host in picked, true, uniqueUid) { host -> picked = if (host in picked) picked - host else picked + host } }
                if (others.isNotEmpty()) {
                    item { SectionToggle("Другие имена (${others.size})", all) { all = !all } }
                    if (all) items(others, key = { "o:${it.host}" }) { HostRow(it, it.host in picked, false, uniqueUid) { host -> picked = if (host in picked) picked - host else picked + host } }
                }
                if (addresses.isNotEmpty()) {
                    item {
                        SectionToggle("IP-адреса без проверки имени (${addresses.size})", ips) { ips = !ips }
                        if (ips) Text("IP может использоваться несколькими сервисами. Блокируйте вручную только после проверки.", style = MaterialTheme.typography.labelSmall)
                    }
                    if (ips) items(addresses, key = { "ip:${it.host}" }) { HostRow(it, it.host in picked, false, uniqueUid) { host -> picked = if (host in picked) picked - host else picked + host } }
                }
            }
            Text("Реклама внутри основного сервиса или уже загруженная в игру может остаться. Удаление ручного правила не отключает готовый список.",
                style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                val padding = PaddingValues(horizontal = 5.dp, vertical = 0.dp)
                OutlinedButton(onClick = { confirmReset = true }, enabled = uniqueUid && (projection.observed > 0 || effective.isNotEmpty() || card.blocked.isNotEmpty()),
                    modifier = Modifier.weight(1f).height(48.dp), contentPadding = padding) { Text("Сбросить", maxLines = 1, softWrap = false) }
                OutlinedButton(onClick = { picked = suspects.map { it.host }.take(remaining).toSet() }, enabled = uniqueUid && suspects.isNotEmpty() && remaining > 0,
                    modifier = Modifier.weight(1f).height(48.dp), contentPadding = padding) { Text("Все похожие", maxLines = 1, softWrap = false, overflow = TextOverflow.Ellipsis) }
                Button(onClick = { if (eligible.any { it in projection.addressSet }) confirmIp = true else savePicked() }, enabled = uniqueUid && eligible.isNotEmpty(),
                    modifier = Modifier.weight(1f).height(48.dp), contentPadding = padding) { Text("Блок (${eligible.size})", maxLines = 1, softWrap = false) }
            }
        }
    }
    if (confirmReset) AlertDialog(onDismissRequest = { confirmReset = false },
        title = { Text("Начать с нуля?") },
        text = { Text("Для ${app.label} будут удалены наблюдения и ручные правила, а список известных сетей выключен. Остальные игры не затрагиваются.") },
        confirmButton = { TextButton(onClick = { confirmReset = false; picked = emptySet(); onSave(card.resetAds(pkg)) }) { Text("Сбросить") } },
        dismissButton = { TextButton(onClick = { confirmReset = false }) { Text("Отмена") } })
    if (confirmLegacy) AlertDialog(onDismissRequest = { confirmLegacy = false },
        title = { Text("Перенести общие правила?") },
        text = { Text("Только для ${app.label}. Для остальных игр правила не копируются.") },
        confirmButton = { TextButton(onClick = { confirmLegacy = false; onSave(card.assignLegacyAds(pkg)) }) { Text("Перенести") } },
        dismissButton = { TextButton(onClick = { confirmLegacy = false }) { Text("Отмена") } })
    if (confirmIp) AlertDialog(onDismissRequest = { confirmIp = false },
        title = { Text("Заблокировать IP-адреса?") },
        text = { Text("Адрес может обслуживать и рекламу, и нужные игре серверы. Правило затронет только ${app.label}.") },
        confirmButton = { TextButton(onClick = { confirmIp = false; savePicked() }) { Text("Блокировать") } },
        dismissButton = { TextButton(onClick = { confirmIp = false }) { Text("Отмена") } })
}

@Composable
private fun SectionToggle(title: String, open: Boolean, toggle: () -> Unit) {
    Row(Modifier.fillMaxWidth().clickable(onClick = toggle).padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(title, Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
        Text(if (open) "Скрыть" else "Показать", color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
    }
}

@Composable
private fun HostRow(seen: AdMenuRow, selected: Boolean, suspect: Boolean, uniqueUid: Boolean, toggle: (String) -> Unit) {
    val enabled = uniqueUid && !seen.essential
    Row(Modifier.fillMaxWidth().clickable(enabled = enabled) { toggle(seen.host) }, verticalAlignment = Alignment.CenterVertically) {
        Checkbox(selected, { toggle(seen.host) }, enabled = enabled)
        Column(Modifier.weight(1f)) {
            Text(seen.host, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium)
            Text(listOfNotNull(seen.kind?.title, if (seen.essential) "нужен приложению" else null, if (seen.ip) "IP" else null, "наблюдений: ${seen.count}").joinToString(" · "),
                style = MaterialTheme.typography.labelSmall, color = if (suspect) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
