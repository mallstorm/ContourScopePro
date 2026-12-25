package ms.contour.scope.design

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.background
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import kotlin.math.roundToInt

/** A real two-axis palette; brightness never changes contrast family during a gesture. */
@Composable
fun AppearancePicker() {
    val context = LocalContext.current
    val hue = ThemePrefs.hue
    val shade = ThemePrefs.shade
    val dark = ThemePalette.isDark(shade)
    val brightness = ThemePalette.familyBrightness(shade)
    val scheme = MaterialTheme.colorScheme
    Text("Цветовая палитра", style = MaterialTheme.typography.titleSmall)
    Text("Горизонтально — цвет, вертикально — яркость. Тёмный или светлый текст зависит только от выбранного режима.",
        style = MaterialTheme.typography.bodySmall, color = scheme.onSurfaceVariant)
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        FilterChip(selected = dark, onClick = { ThemePrefs.setAppearance(context, hue, ThemePalette.shadeFor(true, brightness)) },
            label = { Text("Тёмная") }, modifier = Modifier.weight(1f))
        FilterChip(selected = !dark, onClick = { ThemePrefs.setAppearance(context, hue, ThemePalette.shadeFor(false, brightness)) },
            label = { Text("Светлая") }, modifier = Modifier.weight(1f))
    }
    val strips = remember(dark) {
        (0 until 40).map { row ->
            val b = 1f - (row + .5f) / 40f
            (0..24).map { col -> ThemePalette.fieldColor(col * 15f, dark, b) }
        }
    }
    val onChange by rememberUpdatedState<(Float, Float, Boolean) -> Unit> { h, b, save ->
        ThemePrefs.setAppearance(context, h, ThemePalette.shadeFor(dark, b), save)
    }
    Canvas(Modifier.fillMaxWidth().height(154.dp).clip(RoundedCornerShape(10.dp))
        .semantics {
            contentDescription = "Цветовое поле"
            stateDescription = "Оттенок ${hue.roundToInt()} градусов, яркость ${(brightness * 100).roundToInt()} процентов"
            customActions = listOf(
                CustomAccessibilityAction("Следующий цвет") { onChange((hue + 15f) % 360f, brightness, true); true },
                CustomAccessibilityAction("Предыдущий цвет") { onChange((hue + 345f) % 360f, brightness, true); true },
                CustomAccessibilityAction("Ярче") { onChange(hue, (brightness + .05f).coerceAtMost(1f), true); true },
                CustomAccessibilityAction("Темнее") { onChange(hue, (brightness - .05f).coerceAtLeast(0f), true); true }
            )
        }.pointerInput(dark) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false)
                fun choose(point: Offset, save: Boolean) {
                    onChange((point.x / size.width.coerceAtLeast(1)).coerceIn(0f, 1f) * 360f,
                        1f - (point.y / size.height.coerceAtLeast(1)).coerceIn(0f, 1f), save)
                }
                var last = down.position
                down.consume()
                choose(last, false)
                try {
                    do {
                        val event = awaitPointerEvent()
                        val change = event.changes.firstOrNull { it.id == down.id } ?: break
                        last = change.position
                        choose(last, false)
                        change.consume()
                    } while (change.pressed)
                } finally {
                    choose(last, true)
                }
            }
        }) {
        val rowHeight = size.height / strips.size
        strips.forEachIndexed { index, colors ->
            drawRect(Brush.horizontalGradient(colors, startX = 0f, endX = size.width),
                topLeft = Offset(0f, rowHeight * index), size = Size(size.width, rowHeight + 0.5f))
        }
        val radius = 10.dp.toPx()
        val center = Offset((hue / 360f * size.width).coerceIn(radius, (size.width - radius).coerceAtLeast(radius)),
            ((1f - brightness) * size.height).coerceIn(radius, (size.height - radius).coerceAtLeast(radius)))
        drawCircle(Color.Black.copy(alpha = .8f), radius, center, style = Stroke(4.dp.toPx()))
        drawCircle(Color(0xFFF5EEDF), radius, center, style = Stroke(2.dp.toPx()))
        drawCircle(ThemePalette.fieldColor(hue, dark, brightness), radius * .64f, center)
    }
    Row(Modifier.fillMaxWidth().padding(top = 5.dp), horizontalArrangement = Arrangement.SpaceBetween) {
        Text("Цвет ${hue.roundToInt()}°", style = MaterialTheme.typography.labelSmall, color = scheme.onSurfaceVariant)
        Text("Яркость ${(brightness * 100).roundToInt()}%", style = MaterialTheme.typography.labelSmall, color = scheme.onSurfaceVariant)
    }
    Text("Готовые темы", Modifier.padding(top = 10.dp), style = MaterialTheme.typography.titleSmall)
    ThemePreset.entries.chunked(2).forEach { row ->
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            row.forEach { preset ->
                FilterChip(selected = preset.matches(hue, shade),
                    onClick = { ThemePrefs.setAppearance(context, preset.hue, preset.shade) },
                    label = { Text(preset.title) },
                    leadingIcon = { Box(Modifier.size(14.dp).background(
                        ThemePalette.fieldColor(preset.hue, ThemePalette.isDark(preset.shade), ThemePalette.familyBrightness(preset.shade)), CircleShape)) },
                    modifier = Modifier.weight(1f))
            }
        }
    }
}
