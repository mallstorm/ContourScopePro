package ms.contour.scope.vpn

import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import androidx.compose.foundation.layout.*
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private fun minutesText(ms: Long): String {
    val m = (ms / 60_000).coerceAtLeast(0)
    return if (m >= 60) "${m / 60} ч ${m % 60} мин" else "$m мин"
}
private fun intervalLabel(min: Int) = if (min >= 60) "${min / 60} ч" else "$min мин"

// ------------------------------------------------------------------ Ротация

@Composable
internal fun RotationTab(vm: VpnViewModel) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val t = tones
    var enabled by remember { mutableStateOf(VpnRotation.enabled(context)) }
    var interval by remember { mutableIntStateOf(VpnRotation.intervalMin(context)) }
    var pool by remember { mutableStateOf(VpnRotation.pool(context)) }
    var busy by remember { mutableStateOf(false) }
    var note by remember { mutableStateOf("") }
    var tick by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(2000); tick++ } }
    val stats = remember(tick) { VpnRotation.stats(context) }
    val events = remember(tick) { VpnRotation.events(context) }
    val nextAt = remember(tick) { VpnRotation.nextAt(context) }
    val now = remember(tick) { System.currentTimeMillis() }
    val current = vm.serverList.firstOrNull { it.id == vm.runningProfileId }

    SectionTitle("Ротация серверов")
    SoftCard(padding = 12.dp, color = if (enabled) t.goodSoft else MaterialTheme.colorScheme.surfaceContainerLowest) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(if (enabled) "Ротация включена" else "Ротация выключена", style = MaterialTheme.typography.titleSmall)
                Text(
                    when {
                        !enabled -> "Пул из 2–10 серверов, смена раз в 30 мин, 1, 2 или 6 часов"
                        !vm.serverActive -> "Ждёт включения VPN через сервер"
                        else -> (current?.let { Countries.flag(Countries.of(it.name, it.endpoint)) + " " + it.name.ifEmpty { it.endpoint } } ?: "Сервер") +
                            (if (nextAt > now) " · смена через ${minutesText(nextAt - now)}" else " · смена при ближайшей проверке")
                    },
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Switch(checked = enabled, onCheckedChange = {
                if (it && pool.size < 2) { toast(context, "Отметьте минимум 2 сервера в пуле"); return@Switch }
                enabled = it; VpnRotation.setEnabled(context, it)
            })
        }
    }

    Spacer(Modifier.height(8.dp))
    Text("Как часто менять сервер", style = MaterialTheme.typography.labelLarge)
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        VpnRotation.INTERVALS.forEach { m -> MiniChip(intervalLabel(m), interval == m) { interval = m; VpnRotation.setInterval(context, m) } }
    }
    Text("Проверка отклика каждые ~15 минут. Если текущий сервер ухудшился или пропал, смена произойдёт раньше срока.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

    Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        OutlinedButton(onClick = {
            busy = true; scope.launch { note = withContext(Dispatchers.IO) { runCatching { VpnRotation.tick(context) }.getOrElse { it.message ?: "Ошибка" } }; busy = false }
        }, enabled = !busy && pool.size >= 2, modifier = Modifier.weight(1f)) {
            if (busy) CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp) else Icon(Icons.Rounded.NetworkPing, null, Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp)); Text("Проверить")
        }
        Button(onClick = {
            busy = true; scope.launch { note = withContext(Dispatchers.IO) { runCatching { VpnRotation.tick(context, force = true) }.getOrElse { it.message ?: "Ошибка" } }; busy = false }
        }, enabled = !busy && pool.size >= 2 && vm.serverActive, modifier = Modifier.weight(1f)) { Icon(Icons.Rounded.SwapHoriz, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Сменить сейчас") }
    }
    if (note.isNotEmpty()) Text(note, style = MaterialTheme.typography.bodySmall, color = t.info, modifier = Modifier.padding(top = 6.dp))

    SectionTitle("Пул серверов · ${pool.size}/${VpnRotation.MAX_POOL}")
    if (vm.serverList.isEmpty()) SoftCard { Text("Сначала добавьте серверы на вкладке «Серверы».", style = MaterialTheme.typography.bodyMedium) }
    vm.serverList.forEach { s ->
        val inPool = s.id in pool
        val st = stats[s.id]
        val running = vm.serverActive && vm.runningProfileId == s.id
        val code = Countries.of(s.name, s.endpoint)
        SoftCard(padding = 10.dp, modifier = Modifier.padding(bottom = 6.dp), onClick = {
            val next = if (inPool) pool - s.id else if (pool.size < VpnRotation.MAX_POOL) pool + s.id else { toast(context, "В пуле не больше ${VpnRotation.MAX_POOL} серверов"); pool }
            pool = next; VpnRotation.setPool(context, next)
        }) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(checked = inPool, onCheckedChange = null)
                Spacer(Modifier.width(8.dp))
                Text(Countries.flag(code), style = MaterialTheme.typography.titleLarge)
                Spacer(Modifier.width(8.dp))
                Column(Modifier.weight(1f)) {
                    Text(s.name.ifEmpty { s.endpoint }, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(if (st != null && st.checkedAt > 0) "проверен ${minutesText(now - st.checkedAt)} назад" else s.type.uppercase() + " · " + s.endpoint,
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                if (running) Pill("Сейчас", t.good, t.goodSoft)
                else if (inPool && st != null) {
                    if (st.dropped) Pill("Исключён", t.bad, t.badSoft)
                    else if (st.ema >= 0) Pill("${st.ema.toInt()} мс", if (st.ema <= 150) t.good else t.warn, if (st.ema <= 150) t.goodSoft else t.warnSoft)
                    else Pill("нет данных", t.warn, t.warnSoft)
                }
            }
        }
    }

    if (events.isNotEmpty()) {
        SectionTitle("Журнал ротации")
        val fmt = remember { SimpleDateFormat("dd.MM HH:mm", Locale.getDefault()) }
        SoftCard(padding = 10.dp) {
            events.take(10).forEach { e ->
                Row(Modifier.padding(vertical = 2.dp)) {
                    Text(fmt.format(Date(e.time)), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.outline, fontFamily = FontFamily.Monospace)
                    Spacer(Modifier.width(8.dp))
                    Text(e.text, style = MaterialTheme.typography.bodySmall)
                }
            }
        }
    }
    Text("Смена горячая: туннель телефона не пересоздаётся, но соединения, открытые через старый сервер, переустанавливаются приложениями автоматически. Страна меняется, когда в пуле есть серверы разных стран.",
        style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, modifier = Modifier.padding(top = 8.dp))
}

// ------------------------------------------------------------------ Главное и «Ещё»

@Composable
private fun BigRow(icon: androidx.compose.ui.graphics.vector.ImageVector, title: String, sub: String, onClick: () -> Unit, trailing: @Composable () -> Unit = { Icon(Icons.Rounded.ChevronRight, null, tint = MaterialTheme.colorScheme.outline) }) {
    SoftCard(padding = 12.dp, onClick = onClick, modifier = Modifier.padding(bottom = 8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconBadge(icon, tones.info, MaterialTheme.colorScheme.surfaceContainerLow, 42.dp)
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(sub, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(8.dp))
            trailing()
        }
    }
}

/** Главное: четыре понятных действия вместо восьми вкладок. */
@Composable
internal fun VpnMainTab(vm: VpnViewModel, onTab: (Int) -> Unit) {
    val context = LocalContext.current
    var rot by remember { mutableStateOf(VpnRotation.enabled(context)) }
    val server = vm.serverList.firstOrNull { it.id == (if (vm.serverActive) vm.runningProfileId else vm.selectedServer) }
    val ping = server?.let { vm.serverPings[it.id] }
    Spacer(Modifier.height(6.dp))
    BigRow(Icons.Rounded.Dns, "Сервер",
        if (server == null) "Сервера нет. Добавьте ключ или найдите бесплатные" else Countries.flag(Countries.of(server.name, server.endpoint)) + " " + server.name.ifEmpty { server.endpoint } + (if (ping != null && ping >= 0) " · $ping мс" else ""),
        { onTab(1) })
    BigRow(Icons.Rounded.Autorenew, "Автосмена сервера",
        if (rot) "Включено: смена каждые ${VpnRotation.intervalMin(context).let { if (it >= 60) "${it / 60} ч" else "$it мин" }}" else "Страна будет меняться по расписанию",
        { onTab(6) }) {
        Switch(checked = rot, onCheckedChange = {
            if (it && VpnRotation.pool(context).size < 2) { toast(context, "Выберите 2 и больше серверов"); onTab(6) } else { rot = it; VpnRotation.setEnabled(context, it) }
        })
    }
    if (vm.targets.isNotEmpty()) {
        val scope = if (vm.targetsExcluded) "Все, кроме ${vm.targets.size}" else "Выбрано: ${vm.targets.size}"
        Text("Старый список приложений: $scope. Для отдельных приложений используйте карточки.",
            style = MaterialTheme.typography.bodySmall)
        TextButton(onClick = { vm.chooseTargets(emptySet(), excluded = false) }, enabled = !vm.active && !vm.busy) { Text("Сбросить список") }
    }
    BigRow(Icons.Rounded.MoreHoriz, "Ещё", "Свои адреса, DNS, правила доменов и журнал", { onTab(9) })
}

@Composable
internal fun MoreTab(onTab: (Int) -> Unit) {
    Spacer(Modifier.height(6.dp))
    BigRow(Icons.Rounded.Link, "Свои адреса сайтов", "Подменить IP для сайта (файл Hosts)", { onTab(0) })
    BigRow(Icons.Rounded.AccountTree, "Правила для доменов",
        "Напрямую, через сервер или блокировать", { onTab(3) })
    BigRow(Icons.Rounded.Dns, "DNS-серверы", "Какими серверами пользоваться для имён сайтов", { onTab(2) })
    BigRow(Icons.Rounded.Description, "Журнал событий", "Что делал VPN и почему не подключился", { onTab(5) })
}

/** Журнал именно карточек, а не остановленного профиля устройства. */
@Composable
internal fun AppRoutesLog() {
    var entries by remember { mutableStateOf(emptyList<String>()) }
    LaunchedEffect(Unit) {
        while (true) {
            entries = ms.contour.scope.uce.AppRouteService.journal().takeLast(80).asReversed()
            delay(1_000)
        }
    }
    SectionTitle("Журнал маршрутизации")
    if (entries.isEmpty()) Text("Событий пока нет.", style = MaterialTheme.typography.bodySmall)
    entries.forEach { Text(it, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(vertical = 3.dp)) }
}
