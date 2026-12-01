package ms.contour.scope.uce

import android.util.LruCache
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.ExpandMore
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.graphics.drawable.toBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import ms.contour.scope.design.tones

/** Общие элементы «гармошки» маршрутизации: секция, значок приложения, номер сервера, полоски задержки. */

private val icons = LruCache<String, ImageBitmap>(160)

/** Настоящий значок приложения; пока он не загружен или приложения нет, — первая буква названия. */
@Composable
internal fun AppIcon(pkg: String, label: String, size: Dp = 40.dp) {
    val context = LocalContext.current
    val image by produceState(icons.get(pkg), pkg) {
        if (value == null) value = withContext(Dispatchers.IO) {
            runCatching { context.packageManager.getApplicationIcon(pkg).toBitmap(96, 96).asImageBitmap() }.getOrNull()?.also { icons.put(pkg, it) }
        }
    }
    val loaded = image
    if (loaded != null) Image(loaded, null, Modifier.size(size).clip(RoundedCornerShape(size / 4)))
    else Box(Modifier.size(size).clip(RoundedCornerShape(size / 4)).background(MaterialTheme.colorScheme.primaryContainer), contentAlignment = Alignment.Center) {
        Text(label.trim().take(1).uppercase().ifEmpty { "?" }, color = MaterialTheme.colorScheme.onPrimaryContainer,
            fontWeight = FontWeight.Bold, fontSize = (size.value * 0.45f).sp)
    }
}

/** Раздел гармошки: шапка нажимается целиком, содержимое выезжает под ней. */
@Composable
internal fun AccordionSection(open: Boolean, onToggle: () -> Unit, modifier: Modifier = Modifier, header: @Composable RowScope.() -> Unit,
                              content: @Composable ColumnScope.() -> Unit) {
    val shape = RoundedCornerShape(18.dp)
    val edge = if (open) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant
    Column(modifier.fillMaxWidth().clip(shape).background(MaterialTheme.colorScheme.surfaceContainerLowest).border(if (open) 1.5.dp else 1.dp, edge, shape)) {
        AccordionHeader(open, onToggle, header)
        AccordionBody(open, content)
    }
}

@Composable
internal fun AccordionHeader(open: Boolean, onToggle: () -> Unit, content: @Composable RowScope.() -> Unit) {
    val turn by animateFloatAsState(if (open) 180f else 0f, label = "chevron")
    Row(Modifier.fillMaxWidth().clickable(onClickLabel = if (open) "Свернуть" else "Развернуть", onClick = onToggle).heightIn(min = 56.dp)
        .padding(start = 12.dp, end = 8.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        content()
        Icon(Icons.Rounded.ExpandMore, null, Modifier.rotate(turn), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
internal fun AccordionBody(open: Boolean, content: @Composable ColumnScope.() -> Unit) {
    AnimatedVisibility(open, enter = expandVertically(spring(stiffness = Spring.StiffnessMediumLow)) + fadeIn(),
        exit = shrinkVertically(spring(stiffness = Spring.StiffnessMedium)) + fadeOut()) {
        Column(Modifier.fillMaxWidth(), content = content)
    }
}

/** Отметка сервера: пустой круг или номер по порядку (1 — основной). */
@Composable
internal fun OrderBadge(order: Int, size: Dp = 28.dp, single: Boolean = false) {
    val on = order > 0
    Box(Modifier.size(size).clip(CircleShape)
        .background(if (on) MaterialTheme.colorScheme.primary else Color.Transparent)
        .border(if (on) 0.dp else 1.5.dp, if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline, CircleShape),
        contentAlignment = Alignment.Center) {
        if (on) {
            if (single) Icon(Icons.Rounded.Check, null, Modifier.size(size * 0.65f), tint = MaterialTheme.colorScheme.onPrimary)
            else Text("$order", color = MaterialTheme.colorScheme.onPrimary, style = MaterialTheme.typography.labelLarge)
        }
    }
}

internal fun latencyBars(ms: Long) = when { ms < 0 -> 0; ms <= 300 -> 4; ms <= 800 -> 3; ms <= 1500 -> 2; else -> 1 }

/** Скорость одним взглядом: чем меньше задержка, тем больше полосок. */
@Composable
internal fun LatencyBars(ms: Long) {
    val lit = latencyBars(ms)
    val t = tones
    val color = when { lit >= 3 -> t.good; lit == 2 -> t.warn; else -> t.bad }
    Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.Bottom) {
        for (i in 1..4) Box(Modifier.width(3.5.dp).height((3 + i * 3).dp).clip(RoundedCornerShape(2.dp))
            .background(if (i <= lit) color else MaterialTheme.colorScheme.outlineVariant))
    }
}

/** Крупная кнопка-переключатель внутри карточки. */
@Composable
internal fun ActionTile(icon: ImageVector, title: String, active: Boolean, modifier: Modifier = Modifier, enabled: Boolean = true, onClick: () -> Unit) {
    val shape = RoundedCornerShape(14.dp)
    val background = if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceContainer
    val content = if (active) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface.copy(alpha = if (enabled) 1f else 0.45f)
    Column(modifier.clip(shape).background(background).clickable(enabled = enabled, onClick = onClick).heightIn(min = 52.dp).padding(vertical = 6.dp, horizontal = 2.dp),
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
        Icon(icon, null, Modifier.size(20.dp), tint = content)
        Text(title, color = content, style = MaterialTheme.typography.labelSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

/** Значок-флаг без букв; для неизвестной страны — глобус. */
internal fun flagEmoji(country: String): String =
    if (country.length != 2 || !country.all { it in 'A'..'Z' }) "🌐"
    else country.map { String(Character.toChars(0x1F1E6 + (it - 'A'))) }.joinToString("")

internal fun countryName(country: String): String {
    if (country.isBlank()) return "Страна не определена"
    if (country.length != 2) return country
    val russian = java.util.Locale("ru")
    return java.util.Locale("", country).getDisplayCountry(russian).ifBlank { country }
}

/** Значки приложений карточки стопкой внахлёст; не поместившиеся считает кружок «+N». */
@Composable
internal fun AppStack(apps: List<AppRef>, size: Dp, shown: Int = 4) {
    if (apps.size == 1) { AppIcon(apps.first().pkg, apps.first().label, size); return }
    val ring = MaterialTheme.colorScheme.surfaceContainerLowest
    val step = size * 0.62f
    val visible = apps.take(shown)
    val rest = apps.size - visible.size
    val count = visible.size + if (rest > 0) 1 else 0
    Box(Modifier.width(size + step * (count - 1)).height(size)) {
        // Первое приложение лежит сверху.
        if (rest > 0) Box(Modifier.offset(x = step * visible.size).size(size).clip(CircleShape).background(ring).padding(2.dp)
            .clip(CircleShape).background(MaterialTheme.colorScheme.primaryContainer), contentAlignment = Alignment.CenterEnd) {
            Text("+$rest", Modifier.padding(end = size * 0.08f), style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onPrimaryContainer, maxLines = 1)
        }
        for (i in visible.indices.reversed()) Box(Modifier.offset(x = step * i).size(size).clip(RoundedCornerShape(size * 0.3f)).background(ring).padding(2.dp)) {
            AppIcon(visible[i].pkg, visible[i].label, size - 4.dp)
        }
    }
}
