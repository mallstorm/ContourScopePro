package ms.contour.scope.uce

import ms.contour.scope.design.AppIcon
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.SegmentedTabs
import ms.contour.scope.design.tones

/** Что известно о карточке в работающем туннеле. */
internal data class LiveCard(val health: CardHealth?, val site: CardHealth?, val traffic: AppTraffic, val suggest: Long = 0, val dnsTraffic: DnsTransfer? = null)

internal enum class CardTone { GOOD, WAIT, BAD, IDLE }

/** Only identify ByeDPI by a port actually observed/remembered by its own runtime. */
internal data class DpiCardStatus(
    val rememberedPort: Int? = null,
    val runtimePort: Int? = null,
    val phase: ms.contour.scope.dpi.DpiPhase = ms.contour.scope.dpi.DpiPhase.STOPPED
) {
    fun identifies(server: ServerRecord): Boolean = server.userProvided &&
        server.protocol == Protocol.SOCKS5 && server.host == "127.0.0.1" &&
        (server.port == rememberedPort || server.port == runtimePort)
    fun phaseFor(server: ServerRecord) = if (runtimePort == server.port) phase else ms.contour.scope.dpi.DpiPhase.STOPPED
    fun availablePort(): Int? = runtimePort?.takeIf { phase == ms.contour.scope.dpi.DpiPhase.RUNNING && it in 1024..65535 }
}

private fun localProxy(server: ServerRecord) = server.protocol.classic &&
    (server.host == "localhost" || server.host == "::1" || server.host == "0:0:0:0:0:0:0:1" || (server.host.startsWith("127.") && server.host.split('.').let { parts ->
        parts.size == 4 && parts.all { (it.toIntOrNull() ?: -1) in 0..255 }
    }))

private fun localCardSummary(server: ServerRecord, health: CardHealth?, pending: Boolean, dpi: DpiCardStatus): Pair<String, CardTone> {
    val byDpi = dpi.identifies(server)
    val name = if (byDpi) "Локальный DPI" else "Локальный " + server.protocol.wire.uppercase()
    return when {
        pending -> "$name · применить" to CardTone.WAIT
        byDpi && dpi.phaseFor(server) == ms.contour.scope.dpi.DpiPhase.STOPPED -> "$name · выключен" to CardTone.IDLE
        byDpi && dpi.phaseFor(server) == ms.contour.scope.dpi.DpiPhase.STARTING -> "$name · запуск" to CardTone.WAIT
        byDpi && dpi.phaseFor(server) == ms.contour.scope.dpi.DpiPhase.ERROR -> "$name · ошибка" to CardTone.BAD
        health?.ok == false -> "$name · не отвечает" to CardTone.BAD
        !AppRoutes.usable(server) -> "$name · не проверен" to CardTone.BAD
        else -> (if (byDpi) "$name · SOCKS5" else "$name · ${server.port}") to when {
            health?.ok == true -> CardTone.GOOD
            health != null -> CardTone.WAIT
            else -> CardTone.IDLE
        }
    }
}

/** Строка свёрнутой карточки: главное о маршруте и его состоянии. */
internal fun cardSummary(route: AppRoute, server: ServerRecord?, health: CardHealth?, pending: Boolean,
                         dpi: DpiCardStatus = DpiCardStatus()): Pair<String, CardTone> = when {
    !route.enabled -> if (pending) "Выключение · применить" to CardTone.WAIT else "Выключена" to CardTone.IDLE
    !route.assigned -> "Выберите сервер" to CardTone.BAD
    !route.direct && server == null -> "Сервер удалён из базы" to CardTone.BAD
    !route.direct && server != null && localProxy(server) -> localCardSummary(server, health, pending, dpi)
    !route.direct && server != null && !AppRoutes.usable(server) -> "Сервер не годится, выберите другой" to CardTone.BAD
    CloudWarp.isProfile(server) -> when {
        pending -> "Облачный шлюз · применить" to CardTone.WAIT
        health?.ok == false -> "WARP · не подтверждён" to CardTone.BAD
        health?.ok == true -> (if (CloudMasque.isProfile(server)) "WARP MASQUE · подтверждён" else "WARP WireGuard · подтверждён") to CardTone.GOOD
        else -> "Облачный шлюз · WARP" to CardTone.IDLE
    }
    pending -> "Ждёт кнопки «Применить»" to CardTone.WAIT
    health?.ok == false -> "Не отвечает" to CardTone.BAD
    route.smartDns != null -> "Smart DNS · ${route.smartDns.providerId}" to if (health?.ok == true) CardTone.GOOD else CardTone.IDLE
    route.direct -> "Напрямую, без сервера" to if (health?.ok == true) CardTone.GOOD else CardTone.IDLE
    else -> listOfNotNull(
        server?.country?.takeIf { it.isNotBlank() }?.let { flag(it) },
        server?.protocol?.wire?.uppercase(),
        server?.latencyMs?.takeIf { it >= 0 }?.let { "$it мс" },
        (route.chain().size - 1).takeIf { it > 0 }?.let { "ещё $it" }
    ).joinToString(" · ") to when {
        health?.ok == true -> CardTone.GOOD
        health != null -> CardTone.WAIT
        else -> CardTone.IDLE
    }
}

/** Карточка приложения гармошкой: свёрнутая показывает маршрут и состояние, раскрытая — всё управление. */
@Composable
internal fun AppCardView(
    route: AppRoute, servers: Map<Long, ServerRecord>, live: LiveCard?, pending: Boolean, open: Boolean,
    onToggle: () -> Unit, onEnabled: (Boolean) -> Unit, onDelete: () -> Unit, onServers: () -> Unit, onDirect: () -> Unit, onSmartDns: () -> Unit,
    onRecord: () -> Unit, onDecrypt: () -> Unit, onSites: () -> Unit,
    checkTitle: String, onCheck: (() -> Unit)?, onReturnPrimary: (() -> Unit)?, onSuggest: (Long) -> Unit = {},
    onAddApps: () -> Unit = {}, onSplitApp: (String) -> Unit = {}, onRemoveApp: (String) -> Unit = {}, onAds: () -> Unit = {}, dpi: DpiCardStatus = DpiCardStatus(), onCloudWarp: (() -> Unit)? = null,
    onLocalDpi: (() -> Unit)? = null, pendingActual: String? = null
) {
    val health = live?.health
    val activeId = health?.serverId ?: route.serverId
    val server = servers[activeId]
    val spare = health != null && health.serverId != route.effectiveServerId
    val (summary, tone) = cardSummary(route, server, health, pending, dpi)
    val t = tones
    val dot = when (tone) { CardTone.GOOD -> t.good; CardTone.WAIT -> t.warn; CardTone.BAD -> t.bad; CardTone.IDLE -> MaterialTheme.colorScheme.outline }

    AccordionSection(open, onToggle, header = {
        Box(Modifier.height(44.dp).widthIn(min = 44.dp), contentAlignment = Alignment.CenterStart) {
            Box(Modifier.alpha(if (route.enabled) 1f else 0.4f).padding(end = 2.dp)) { AppStack(route.apps, if (route.apps.size > 1) 36.dp else 42.dp, 3) }
            Box(Modifier.align(Alignment.BottomEnd).size(14.dp).clip(CircleShape).background(MaterialTheme.colorScheme.surfaceContainerLowest).padding(2.dp)
                .clip(CircleShape).background(dot))
        }
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(route.title, Modifier.weight(1f, fill = false), style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (route.record) Icon(Icons.Rounded.FiberManualRecord, "Запись включена", Modifier.size(12.dp), tint = t.bad)
                if (route.decrypt) Icon(Icons.Rounded.LockOpen, "Расшифровка включена", Modifier.size(13.dp), tint = MaterialTheme.colorScheme.primary)
            }
            Text(summary, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis,
                color = when (tone) { CardTone.BAD -> t.bad; CardTone.WAIT -> t.warn; else -> MaterialTheme.colorScheme.onSurfaceVariant })
            if (pendingActual != null) Text("Сейчас: $pendingActual", style = MaterialTheme.typography.labelSmall,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (!open && live?.dnsTraffic != null) Text("DoH общий: ${live.dnsTraffic.label()}", style = MaterialTheme.typography.labelSmall)
        }
        Switch(route.enabled, onEnabled)
    }) {
        Column(Modifier.padding(start = 12.dp, end = 12.dp, bottom = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            CardApps(route, onAddApps, onSplitApp, onRemoveApp)
            SegmentedTabs(listOf("Через сервер", "Напрямую"), if (route.direct) 1 else if (route.assigned) 0 else -1,
                { if (it == 0) onServers() else if (!route.direct) onDirect() }, listOf(Icons.Rounded.Public, Icons.Rounded.PhoneAndroid))
            val routeModes = buildList {
                if (onLocalDpi != null) add(RouteModeTile("Локальный DPI", "Лок. DPI",
                    !route.direct && servers[route.serverId]?.let(dpi::identifies) == true,
                    dpi.availablePort() != null, onLocalDpi))
                if (onCloudWarp != null) add(RouteModeTile("Cloudflare WARP", "CF WARP",
                    CloudWarp.isProfile(server), true, onCloudWarp))
                if (route.direct) {
                    add(RouteModeTile("Основной DNS", "DNS", route.smartDns == null, true,
                        { if (route.smartDns != null) onDirect() }))
                    add(RouteModeTile("Smart DNS", "Smart DNS", route.smartDns != null, true, onSmartDns))
                }
            }
            if (routeModes.isNotEmpty()) RouteModeRow(routeModes)
            if (route.direct) {
                if (route.smartDns != null) {
                    Note(if (route.smartDns.domains.isEmpty()) "Smart DNS · ${route.smartDns.providerId} · все домены"
                        else "Smart DNS · ${route.smartDns.providerId} · доменов: ${route.smartDns.domains.size}")
                } else Note("Без внешнего сервера: сайты видят ваш IP. Действуют свои адреса и DNS")
            }
            else {
                if (route.assigned) RouteRail(route, servers, activeId, health, onServers)
                if (CloudWarp.isProfile(server)) Note("Cloudflare WARP · независимый облачный маршрут")
                if (server != null && dpi.identifies(server)) Note("Локальный ByeDPI · SOCKS5 · ${server.endpoint}. Не внешний VPN-сервер.")
                else OutlinedButton(onClick = onServers, modifier = Modifier.fillMaxWidth()) { Text("Выбрать серверы") }
                if (server != null && !AppRoutes.usable(server)) Note(
                    if (!AppRoutes.supported(server.protocol)) "Этот протокол в карточках не работает. Выберите другой сервер"
                    else "Сервер не прошёл проверку HTTPS: приложение через него не заработает. Выберите другой", error = true)
                if (spare) Note(route.chain().indexOf(activeId).let { at ->
                    if (at >= 0) "Сейчас работает сервер ${at + 1} из ${route.chain().size}" else "Сейчас работает сервер из общего резерва" })
                if (route.assigned) Note((if (route.chain().size > 1) rotationText(route.rotateMinutes).replaceFirstChar { it.uppercase() } + ". " else "") + when {
                    !route.autoReserve -> "Общий резерв выключен"
                    route.anyCountry -> "Общий резерв из любой страны"
                    else -> "Общий резерв из той же страны"
                })
            }
            if (route.smartDns == null && route.sites.isNotEmpty()) Note("Сайты (${route.sites.size}) " + when {
                !route.siteRuleActive -> "— путь для них не выбран, идут как всё приложение"
                route.siteServer == AppRoutes.DIRECT -> "→ напрямую"
                else -> "→ " + (servers[route.siteServer]?.let { "${flag(it.country)} ${it.protocol.title} · ${it.endpoint}" } ?: "сервер удалён из базы")
            } + (live?.site?.takeIf { it.text.isNotEmpty() && route.siteServer > 0 }?.let { " · ${it.text}" } ?: ""), error = live?.site?.ok == false)
            if (pending) Text("Ещё не применено. Нажмите «Применить» вверху", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
            if (live != null) {
                health?.let { Note(it.text + if (it.checkedAt > 0) " · ${stamp(it.checkedAt)}" else "", error = it.ok == false) }
                if (health?.ok == false) servers[live.suggest]?.let { s ->
                    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(MaterialTheme.colorScheme.primaryContainer).padding(start = 12.dp, top = 6.dp, bottom = 6.dp, end = 6.dp),
                        verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text("Замены из этой страны нет. Рабочий сервер из другой:", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onPrimaryContainer)
                            Text("${flagEmoji(s.country)} ${s.endpoint}", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onPrimaryContainer, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(serverLine(s), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onPrimaryContainer, maxLines = 2, overflow = TextOverflow.Ellipsis)
                        }
                        FilledTonalButton(onClick = { onSuggest(s.id) }, contentPadding = PaddingValues(horizontal = 12.dp)) { Text("Взять") }
                    }
                }
                if (route.smartDns != null) Note(live.dnsTraffic?.let { "DoH провайдера (общий): " + it.label() +
                    if (it.active) " · передача" else "" } ?: "DoH: ожидание счётчиков")
                Note((if (route.smartDns != null) "Трафик через прямой выход карточки: " else "Через туннель: ") + "соединений ${live.traffic.connections} · получено ${bytesText(live.traffic.down)} · отправлено ${bytesText(live.traffic.up)}" +
                    if (live.traffic.connections == 0) ". Закройте приложение полностью и откройте снова" else "")
                if (route.smartDns != null) Note("DNS-байты не включают видео и другие данные приложения. Счётчик выхода может быть общим для карточек с одинаковым маршрутом.")
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                ActionTile(Icons.Rounded.FiberManualRecord, "Запись", route.record, Modifier.weight(1f), onClick = onRecord)
                ActionTile(Icons.Rounded.LockOpen, "Расшифровка", route.decrypt, Modifier.weight(1.25f), enabled = route.smartDns == null, onClick = onDecrypt)
                ActionTile(Icons.Rounded.Language, "Сайты", route.sites.isNotEmpty(), Modifier.weight(1f), enabled = route.smartDns == null, onClick = onSites)
                ActionTile(Icons.Rounded.Speed, checkTitle, false, Modifier.weight(1f), enabled = onCheck != null) { onCheck?.invoke() }
            }
            val filtering = remember(route) { route.packages.count { route.effectiveAds(it).isNotEmpty() } }
            val adTitle = remember(route, filtering) { when {
                route.apps.size == 1 && filtering > 0 -> "Реклама и слежка · правил: ${route.effectiveAds(route.pkg).size}"
                filtering > 0 -> "Реклама и слежка · фильтр: $filtering из ${route.apps.size}"
                route.blocked.isNotEmpty() -> "Реклама и слежка · есть старые общие правила"
                else -> "Реклама и слежка: найти и заблокировать"
            } }
            ActionTile(Icons.Rounded.Block, adTitle, filtering > 0, Modifier.fillMaxWidth(), onClick = onAds)
            Row(verticalAlignment = Alignment.CenterVertically) {
                if (spare && onReturnPrimary != null) TextButton(onClick = onReturnPrimary) { Text("Вернуть основной") }
                Spacer(Modifier.weight(1f))
                TextButton(onClick = onDelete) { Text("Удалить карточку", color = MaterialTheme.colorScheme.error) }
            }
        }
    }
}

private data class RouteModeTile(val title: String, val label: String, val selected: Boolean,
                                 val enabled: Boolean, val onClick: () -> Unit)

/** Full-width compact tiles with centered unbroken labels. Prefer equal
 * widths, distribute space according to label width when needed. */
@Composable
private fun RouteModeRow(tiles: List<RouteModeTile>) {
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val gap = 6.dp
        val padding = 4.dp
        // Measure and render the identical explicit text style. Material Text
        // inherits ambient styles; BasicText avoids different font metrics
        // between the measurement and the label drawn in a Surface.
        val style = MaterialTheme.typography.labelMedium.copy(textAlign = TextAlign.Center)
        val measurer = rememberTextMeasurer()
        val density = LocalDensity.current
        fun textWidth(label: String) = with(density) {
            measurer.measure(label, style = style, maxLines = 1, softWrap = false).size.width.toDp()
        } + 2.dp // allow rounding/glyph side bearings
        fun minWidth(label: String) = maxOf(48.dp, textWidth(label) + padding * 2 + 2.dp)
        val gaps = gap * (tiles.size - 1)
        // Keep the full main-DNS name whenever the actual measured row fits.
        // The short names are deliberate labels, never ellipsis or clipping.
        val options = listOf("Основной DNS", "Осн. DNS", "DNS")
        val labels = options.asSequence().map { mainDns ->
            tiles.map { if (it.title == "Основной DNS") mainDns else it.label }
        }.firstOrNull { labels -> labels.fold(gaps) { total, label -> total + minWidth(label) } <= maxWidth }
            ?: tiles.map { it.label }
        val widths = labels.map(::minWidth)
        val minRowWidth = widths.fold(gaps) { total, width -> total + width }
        val rowWidth = maxOf(maxWidth, minRowWidth)
        val extra = (rowWidth - minRowWidth) / tiles.size
        val equal = (rowWidth - gaps) / tiles.size >= widths.maxOrNull()!!
        val colors = MaterialTheme.colorScheme
        Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())) {
            Row(Modifier.width(rowWidth).testTag("route-mode-row"), horizontalArrangement = Arrangement.spacedBy(gap)) {
                tiles.forEachIndexed { index, tile ->
                    val content = (if (tile.selected) colors.onSecondaryContainer else colors.onSurfaceVariant)
                        .let { if (tile.enabled) it else it.copy(alpha = 0.38f) }
                    val outline = (if (tile.selected) colors.secondaryContainer else colors.outline)
                        .let { if (tile.enabled) it else it.copy(alpha = 0.38f) }
                    Surface(
                        modifier = Modifier.weight(if (equal) 1f else (widths[index] + extra).value)
                            .selectable(selected = tile.selected, enabled = tile.enabled, role = Role.Button, onClick = tile.onClick)
                            .semantics { contentDescription = tile.title }
                            .minimumInteractiveComponentSize(),
                        shape = RoundedCornerShape(6.dp),
                        color = if (tile.selected) colors.secondaryContainer else colors.surface,
                        contentColor = content,
                        border = BorderStroke(1.dp, outline),
                    ) {
                        Box(Modifier.fillMaxWidth().heightIn(min = 36.dp).padding(horizontal = padding, vertical = 4.dp),
                            contentAlignment = Alignment.Center) {
                            BasicText(labels[index], modifier = Modifier.width(textWidth(labels[index])),
                                style = style.copy(color = content), maxLines = 1, softWrap = false)
                        }
                    }
                }
            }
        }
    }
}

/** Все приложения карточки. Нажатие на значок — вынести или убрать. */
@Composable
private fun CardApps(route: AppRoute, onAdd: () -> Unit, onSplit: (String) -> Unit, onRemove: (String) -> Unit) {
    var menu by remember(route.id) { mutableStateOf<String?>(null) }
    LazyRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        items(route.apps, key = { it.pkg }) { app ->
            Box {
                Column(Modifier.width(62.dp).clip(RoundedCornerShape(12.dp)).clickable { menu = app.pkg }.padding(vertical = 4.dp),
                    horizontalAlignment = Alignment.CenterHorizontally) {
                    AppIcon(app.pkg, app.label, 36.dp)
                    Text(app.label, style = MaterialTheme.typography.labelSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                DropdownMenu(menu == app.pkg, { menu = null }) {
                    Text(app.label, Modifier.padding(horizontal = 12.dp, vertical = 4.dp), style = MaterialTheme.typography.titleSmall)
                    if (route.apps.size > 1) DropdownMenuItem(text = { Text("Вынести в отдельную карточку") }, onClick = { menu = null; onSplit(app.pkg) })
                    DropdownMenuItem(text = { Text(if (route.apps.size > 1) "Убрать из карточки" else "Удалить карточку") },
                        onClick = { menu = null; onRemove(app.pkg) })
                }
            }
        }
        item(key = " add") {
            Column(Modifier.width(62.dp).clip(RoundedCornerShape(12.dp)).clickable(onClick = onAdd).padding(vertical = 4.dp),
                horizontalAlignment = Alignment.CenterHorizontally) {
                Box(Modifier.size(36.dp).clip(RoundedCornerShape(11.dp)).background(MaterialTheme.colorScheme.primaryContainer), contentAlignment = Alignment.Center) {
                    Icon(Icons.Rounded.Add, null, tint = MaterialTheme.colorScheme.onPrimaryContainer)
                }
                Text("Добавить", style = MaterialTheme.typography.labelSmall, maxLines = 1)
            }
        }
    }
}

@Composable
private fun Note(text: String, error: Boolean = false) = Text(text, style = MaterialTheme.typography.bodySmall,
    color = if (error) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)

private const val RAIL_SHORT = 3

/** Цепочка отмеченных серверов по порядку; работающий сейчас выделен. */
@Composable
private fun RouteRail(route: AppRoute, servers: Map<Long, ServerRecord>, activeId: Long, health: CardHealth?, onClick: () -> Unit) {
    val chain = route.chain()
    var all by remember(route.id) { mutableStateOf(false) }
    // Работающий сервер виден и в свёрнутой цепочке.
    val visible = chain.indices.filter { all || chain.size <= RAIL_SHORT + 1 || it < RAIL_SHORT || chain[it] == activeId }
    val line = MaterialTheme.colorScheme.outlineVariant
    Column(Modifier.fillMaxWidth()) {
        visible.forEachIndexed { position, index ->
            val s = servers[chain[index]]
            val active = chain[index] == activeId
            val activeAt = chain.indexOf(activeId)
            // Сервер выше работающего не отвечает: старую пометку «Работает» не показываем.
            val bypassed = s != null && activeId > 0 && !active && (activeAt < 0 || index < activeAt)
            Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min).clickable(onClick = onClick), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.width(30.dp).fillMaxHeight(), horizontalAlignment = Alignment.CenterHorizontally) {
                    Box(Modifier.width(2.dp).weight(1f).background(if (position == 0) androidx.compose.ui.graphics.Color.Transparent else line))
                    if (active) OrderBadge(index + 1, 24.dp)
                    else Box(Modifier.size(24.dp).clip(CircleShape).border(1.5.dp, MaterialTheme.colorScheme.outline, CircleShape), contentAlignment = Alignment.Center) {
                        Text("${index + 1}", style = MaterialTheme.typography.labelSmall)
                    }
                    Box(Modifier.width(2.dp).weight(1f).background(if (position == visible.lastIndex) androidx.compose.ui.graphics.Color.Transparent else line))
                }
                Row(Modifier.weight(1f).padding(start = 6.dp, top = 3.dp, bottom = 3.dp).clip(RoundedCornerShape(12.dp))
                    .background(if (active) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerLow)
                    .padding(horizontal = 10.dp, vertical = 5.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    val color = if (active) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface
                    Column(Modifier.weight(1f)) {
                        Text(s?.let { "${flagEmoji(it.country)} ${it.endpoint}" } ?: "Сервер удалён из базы", color = color,
                            style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        if (bypassed) Text("не отвечает, работает резерв", color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.labelSmall, maxLines = 1)
                        else if (s != null) Text(serverLine(s), color = color, style = MaterialTheme.typography.labelSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    }
                    if (s != null) LatencyBars(if (s.status.working && !bypassed && !(active && health?.ok == false)) s.latencyMs else -1)
                }
            }
        }
        // Сервер из общего резерва в цепочке не отмечен, но сейчас работает именно он.
        if (activeId > 0 && activeId !in chain) servers[activeId]?.let {
            Note("Из резерва: ${flagEmoji(it.country)} ${it.endpoint} · ${it.protocol.title}")
        }
        Row {
            if (chain.size > RAIL_SHORT + 1) TextButton(onClick = { all = !all }) { Text(if (all) "Свернуть список" else "Все ${chain.size}") }
            Spacer(Modifier.weight(1f))
            TextButton(onClick = onClick) { Text("Изменить серверы") }
        }
    }
}

private fun bytesText(bytes: Long) = when {
    bytes < 1024 -> "$bytes Б"
    bytes < 1_048_576 -> "${bytes / 1024} КБ"
    else -> "%.1f МБ".format(bytes / 1_048_576.0)
}
