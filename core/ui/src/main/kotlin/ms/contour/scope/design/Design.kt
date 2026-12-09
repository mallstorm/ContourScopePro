package ms.contour.scope.design

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.withFrameNanos
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowBack
import androidx.compose.material.icons.rounded.ChevronRight
import androidx.compose.material.icons.rounded.Clear
import androidx.compose.material.icons.rounded.ContentPaste
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.QrCodeScanner
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.Role
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** Запуск QR-сканера; задаётся оболочкой, пока null — значок сканирования не показывается. */
val LocalQrScan = compositionLocalOf<(() -> Unit)?> { null }

/** Кнопка «назад», которую оболочка передаёт экранам раздела; шапки показывают её автоматически. */
val LocalBackAction = compositionLocalOf<(() -> Unit)?> { null }

/**
 * Единая шапка: прямой край, координатная метка и тонкая сигнальная линия.
 * Варианты: корневая (logo = true), «назад + заголовок» (onBack или LocalBackAction), с рядом пилюль/чипов в [content].
 */
@Composable
fun AppHeader(
    title: String, subtitle: String? = null, onBack: (() -> Unit)? = null, logo: Boolean = false,
    actions: @Composable RowScope.() -> Unit = {}, content: (@Composable ColumnScope.() -> Unit)? = null
) {
    val t = tones
    val back = onBack ?: LocalBackAction.current
    Box(Modifier.fillMaxWidth().background(t.headerStart)) {
        Canvas(Modifier.matchParentSize()) {
            val end = Offset(size.width, size.height - 0.5.dp.toPx())
            drawLine(t.headerLine, Offset(0f, end.y), end, strokeWidth = 1.dp.toPx())
            drawLine(t.headerAccent, Offset(14.dp.toPx(), end.y), Offset(48.dp.toPx(), end.y), strokeWidth = 2.dp.toPx())
        }
        Column(Modifier.statusBarsPadding().padding(start = 14.dp, end = 4.dp, top = 2.dp, bottom = 6.dp)) {
            Row(Modifier.heightIn(min = 46.dp), verticalAlignment = Alignment.CenterVertically) {
                if (back != null) {
                    IconButton(onClick = back, modifier = Modifier.size(48.dp)) { Icon(Icons.Rounded.ArrowBack, "Назад", tint = LocalTones.current.onHeader) }
                } else if (logo) {
                    ContourMark(t.headerAccent)
                    Spacer(Modifier.width(10.dp))
                }
                Column(Modifier.weight(1f).padding(vertical = 2.dp)) {
                    Text(title, color = LocalTones.current.onHeader, style = MaterialTheme.typography.headlineSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    if (!subtitle.isNullOrBlank()) Text(subtitle, color = LocalTones.current.onHeaderDim, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                CompositionLocalProvider(LocalContentColor provides LocalTones.current.onHeader) { actions() }
            }
            if (content != null) { Spacer(Modifier.height(4.dp)); Column(Modifier.padding(end = 10.dp), content = content) }
        }
    }
}

/** Фирменная метка: два контура и шкала направления, не системный значок. */
@Composable
private fun ContourMark(ink: Color) {
    Canvas(Modifier.size(27.dp)) {
        val u = size.minDimension / 28f
        fun point(x: Float, y: Float) = Offset(x * u, y * u)
        val outer = Path().apply {
            moveTo(14 * u, 2 * u); lineTo(26 * u, 9 * u); lineTo(26 * u, 19 * u)
            lineTo(14 * u, 26 * u); lineTo(2 * u, 19 * u); lineTo(2 * u, 9 * u); close()
        }
        drawPath(outer, ink, style = Stroke(1.3f * u))
        val inner = Path().apply {
            moveTo(8 * u, 16 * u); lineTo(13 * u, 10 * u); lineTo(19 * u, 10 * u)
            lineTo(21 * u, 13 * u); lineTo(16 * u, 19 * u); lineTo(10 * u, 19 * u)
        }
        drawPath(inner, ink, style = Stroke(1.7f * u))
        drawCircle(ink, radius = 1.55f * u, center = point(14f, 14f))
    }
}

/** Меню «⋮» для шапки. */
@Composable
fun HeaderMenu(items: List<Pair<String, () -> Unit>>) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }, modifier = Modifier.size(48.dp)) { Icon(Icons.Rounded.MoreVert, "Меню", tint = LocalTones.current.onHeader) }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            for ((label, action) in items) DropdownMenuItem(text = { Text(label) }, onClick = { open = false; action() })
        }
    }
}

/** Пилюля состояния в шапке: рамка и значок подсвечиваются аквамарином, когда состояние активно. */
@Composable
fun HeaderPill(text: String, icon: ImageVector, active: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    val t = tones
    val color = if (active) t.headerAccent else LocalTones.current.onHeader
    val shape = RoundedCornerShape(6.dp)
    Box(modifier.heightIn(min = 48.dp).clickable(role = Role.Button, onClick = onClick), contentAlignment = Alignment.Center) {
        Row(
            Modifier.fillMaxWidth().height(28.dp).clip(shape).border(1.dp, if (active) t.headerAccent else t.headerLine, shape)
                .background(t.headerFill).padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center
        ) {
            Icon(icon, null, tint = color, modifier = Modifier.size(14.dp))
            Spacer(Modifier.width(4.dp))
            Text(text, color = color, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}


/** Ряд вкладок-чипов в шапке; выбранный чип — аквамариновый. Прокручивается по горизонтали, если не помещается. */
@OptIn(ExperimentalFoundationApi::class)
@Composable
fun HeaderChips(items: List<String>, selected: Int, onSelect: (Int) -> Unit, icons: List<ImageVector>? = null,
                modifier: Modifier = Modifier, revealSelected: Boolean = false) {
    val t = tones
    Row(modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).selectableGroup(), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
        items.forEachIndexed { index, label ->
            val on = index == selected
            val shape = RoundedCornerShape(6.dp)
            val reveal = if (on && revealSelected) {
                val requester = remember { BringIntoViewRequester() }
                LaunchedEffect(index) { withFrameNanos { }; requester.bringIntoView() }
                Modifier.bringIntoViewRequester(requester)
            } else Modifier
            Box(reveal.heightIn(min = 48.dp).clip(shape).selectable(on, role = Role.Tab, onClick = { onSelect(index) }), contentAlignment = Alignment.Center) {
                Row(
                    Modifier.height(28.dp).clip(shape).then(if (on) Modifier.background(t.aqua) else Modifier.border(1.dp, t.headerLine, shape))
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    val icon = icons?.getOrNull(index)
                    if (icon != null) { Icon(icon, null, tint = if (on) t.onAqua else LocalTones.current.onHeader, modifier = Modifier.size(14.dp)); Spacer(Modifier.width(4.dp)) }
                    Text(label, color = if (on) t.onAqua else LocalTones.current.onHeader, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold, maxLines = 1)
                }
            }
        }
    }
}

/** Сегментированные вкладки на светлом фоне: белая панель, выбранный сегмент залит бирюзой. */
@Composable
fun SegmentedTabs(items: List<String>, selected: Int, onSelect: (Int) -> Unit, icons: List<ImageVector>? = null, modifier: Modifier = Modifier) {
    val c = MaterialTheme.colorScheme
    val shape = RoundedCornerShape(8.dp)
    Row(modifier.fillMaxWidth().clip(shape).background(c.surfaceContainerLowest)
        .border(1.dp, c.outlineVariant, shape).selectableGroup().padding(3.dp)) {
        items.forEachIndexed { index, label ->
            val on = index == selected
            val color = if (on) c.onPrimaryContainer else c.onSurface
            Row(
                Modifier.weight(1f).heightIn(min = 44.dp).clip(RoundedCornerShape(6.dp))
                    .then(if (on) Modifier.background(c.primaryContainer) else Modifier)
                    .selectable(on, role = Role.Tab, onClick = { onSelect(index) }).padding(horizontal = 4.dp, vertical = 3.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center
            ) {
                val icon = icons?.getOrNull(index)
                if (icon != null) { Icon(icon, null, tint = color, modifier = Modifier.size(15.dp)); Spacer(Modifier.width(4.dp)) }
                Text(label, color = color, style = MaterialTheme.typography.labelLarge, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

/** Умная строка: сайт, IP, сеть, ASN, плейлист или поток. Справа — вставка из буфера и запуск. Высота 44 dp. */
@Composable
fun SmartSearchBar(value: String, onValue: (String) -> Unit, placeholder: String, onGo: () -> Unit, modifier: Modifier = Modifier, onPaste: (() -> Unit)? = null, scan: Boolean = false) {
    val scanner = if (scan) LocalQrScan.current else null
    Row(
        modifier.fillMaxWidth().heightIn(min = 50.dp).clip(RoundedCornerShape(8.dp))
            .background(MaterialTheme.colorScheme.surfaceContainerLowest)
            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RoundedCornerShape(8.dp)).padding(start = 10.dp, end = 3.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(Icons.Rounded.Search, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
        Box(Modifier.weight(1f), contentAlignment = Alignment.CenterStart) {
            if (value.isEmpty()) Text(placeholder, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            androidx.compose.foundation.text.BasicTextField(
                value = value, onValueChange = onValue, singleLine = true, modifier = Modifier.fillMaxWidth(),
                textStyle = MaterialTheme.typography.bodyMedium.copy(color = MaterialTheme.colorScheme.onSurface),
                cursorBrush = androidx.compose.ui.graphics.SolidColor(MaterialTheme.colorScheme.primary),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Go, autoCorrectEnabled = false),
                keyboardActions = KeyboardActions(onGo = { onGo() })
            )
        }
        if (value.isNotEmpty()) IconButton(onClick = { onValue("") }, modifier = Modifier.size(36.dp)) { Icon(Icons.Rounded.Clear, "Очистить", modifier = Modifier.size(18.dp)) }
        else if (onPaste != null) IconButton(onClick = onPaste, modifier = Modifier.size(36.dp)) { Icon(Icons.Rounded.ContentPaste, "Вставить из буфера", tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(18.dp)) }
        if (scanner != null) {
            Box(Modifier.padding(horizontal = 2.dp).width(1.dp).height(22.dp).background(MaterialTheme.colorScheme.outlineVariant))
            IconButton(onClick = scanner, modifier = Modifier.size(36.dp)) { Icon(Icons.Rounded.QrCodeScanner, "Сканировать QR", tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp)) }
        }
        Box(
            Modifier.size(44.dp).clip(RoundedCornerShape(6.dp)).background(MaterialTheme.colorScheme.primary).clickable(role = Role.Button, onClick = onGo),
            contentAlignment = Alignment.Center
        ) { Icon(Icons.Rounded.PlayArrow, "Запустить", tint = MaterialTheme.colorScheme.onPrimary, modifier = Modifier.size(20.dp)) }
    }
}

/** Тёмная плитка с белым значком — фирменный значок разделов. */
@Composable
fun ToolIcon(icon: ImageVector, modifier: Modifier = Modifier, size: Dp = 44.dp) {
    val t = tones
    Box(
        modifier.size(size).clip(RoundedCornerShape(size * 0.18f)).background(t.tileStart),
        contentAlignment = Alignment.Center
    ) { Icon(icon, null, tint = Color.White, modifier = Modifier.size(size * 0.54f)) }
}

enum class BadgeKind { GOOD, WARN, BAD, INFO, NEUTRAL, NEW }

/** Статусный бейдж: «Успешно», «Завершено», «Активен», «Резерв», «новое» и т. п. */
@Composable
fun StatusBadge(text: String, kind: BadgeKind = BadgeKind.GOOD, icon: ImageVector? = null, modifier: Modifier = Modifier) {
    val t = tones
    val (color, soft) = when (kind) {
        BadgeKind.GOOD -> t.good to t.goodSoft
        BadgeKind.WARN -> t.warn to t.warnSoft
        BadgeKind.BAD -> t.bad to t.badSoft
        BadgeKind.INFO -> t.info to t.infoSoft
        BadgeKind.NEUTRAL -> MaterialTheme.colorScheme.onSurfaceVariant to MaterialTheme.colorScheme.surfaceContainerHigh
        BadgeKind.NEW -> t.onAqua to t.aqua.copy(alpha = 0.28f)
    }
    Pill(text, color, soft, modifier, icon)
}

class Metric(val icon: ImageVector, val label: String, val value: String)

/** Полоса из нескольких показателей с разделителями («Текущая сеть · Активные проверки · Отчёты»). */
@Composable
fun MetricStrip(items: List<Metric>, modifier: Modifier = Modifier) {
    Row(
        modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp))
            .background(MaterialTheme.colorScheme.surfaceContainerLow)
            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RoundedCornerShape(8.dp)).padding(horizontal = 6.dp, vertical = 5.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        items.forEachIndexed { index, item ->
            if (index > 0) Box(Modifier.width(1.dp).height(24.dp).background(MaterialTheme.colorScheme.outlineVariant))
            Row(Modifier.weight(1f).padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(item.icon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(17.dp))
                Spacer(Modifier.width(5.dp))
                Column {
                    Text(item.label, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(item.value, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
    }
}

/** Заголовок страницы-хаба: фирменная плитка, крупное название и подпись. */
@Composable
fun PageTitle(icon: ImageVector, title: String, subtitle: String, modifier: Modifier = Modifier, trailing: (@Composable RowScope.() -> Unit)? = null) {
    Row(modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        ToolIcon(icon, size = 52.dp)
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.headlineMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(subtitle, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (trailing != null) trailing()
    }
}

/** Короткий заголовок блока с действием справа («История ›»). */
@Composable
fun CompactTitle(title: String, modifier: Modifier = Modifier, action: String? = null, onAction: (() -> Unit)? = null) {
    Row(modifier.fillMaxWidth().padding(top = 6.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
        if (action != null && onAction != null) {
            Row(Modifier.heightIn(min = 36.dp).clip(RoundedCornerShape(10.dp)).clickable(onClick = onAction).padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(action, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
                Icon(Icons.Rounded.ChevronRight, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(18.dp))
            }
        }
    }
}

/** Карточка раздела: значок, название, описание и до двух показателей справа. */
@Composable
fun HubCard(icon: ImageVector, title: String, subtitle: String, stats: List<Pair<ImageVector, String>>, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Row(
        modifier.fillMaxWidth().heightIn(min = 48.dp).clip(RoundedCornerShape(8.dp))
            .background(MaterialTheme.colorScheme.surfaceContainerLowest).border(1.dp, MaterialTheme.colorScheme.outlineVariant, RoundedCornerShape(8.dp))
            .clickable(role = Role.Button, onClick = onClick).padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        ToolIcon(icon, size = 34.dp)
        Spacer(Modifier.width(10.dp))
        Column(Modifier.weight(1.25f)) {
            Text(title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
        Box(Modifier.padding(horizontal = 8.dp).width(1.dp).height(34.dp).background(MaterialTheme.colorScheme.outlineVariant))
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            for ((statIcon, text) in stats.take(2)) Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(statIcon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(15.dp))
                Spacer(Modifier.width(5.dp))
                Text(text, style = MaterialTheme.typography.labelMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        Icon(Icons.Rounded.ChevronRight, null, tint = MaterialTheme.colorScheme.outline)
    }
}


/** Компактная плашка-фильтр высотой 28 dp (группы каналов, статусы). Необязательная цветная точка слева. */
@Composable
fun MiniChip(text: String, selected: Boolean, modifier: Modifier = Modifier, dot: Color? = null, onClick: () -> Unit) {
    val shape = RoundedCornerShape(50)
    val fg = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface
    Row(
        modifier.height(28.dp).clip(shape)
            .then(if (selected) Modifier.background(MaterialTheme.colorScheme.primary) else Modifier.background(MaterialTheme.colorScheme.surfaceContainerLowest).border(1.dp, MaterialTheme.colorScheme.outlineVariant, shape))
            .clickable(onClick = onClick).padding(horizontal = 10.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        if (dot != null) { Box(Modifier.size(8.dp).clip(shape).background(dot)); Spacer(Modifier.width(5.dp)) }
        Text(text, style = MaterialTheme.typography.labelLarge, color = fg, maxLines = 1)
    }
}
