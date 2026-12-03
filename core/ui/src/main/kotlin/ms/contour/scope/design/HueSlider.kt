@file:OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)

package ms.contour.scope.design

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Slider
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

/** Ползунок оттенка: дорожка — радуга от красного до пурпурного, бегунок окрашен в выбранный оттенок. */
@Composable
fun HueSlider(value: Float, onValueChange: (Float) -> Unit, modifier: Modifier = Modifier, onValueChangeFinished: (() -> Unit)? = null) {
    val rainbow = (0..12).map { ThemePalette.swatch(it * 30f) }
    Slider(
        value = value.coerceIn(0f, 360f), onValueChange = onValueChange, modifier = modifier, valueRange = 0f..360f, onValueChangeFinished = onValueChangeFinished,
        thumb = {
            Canvas(Modifier.size(26.dp)) {
                drawCircle(Color.White, radius = size.minDimension / 2)
                drawCircle(ThemePalette.swatch(value), radius = size.minDimension / 2 - 4.dp.toPx())
            }
        },
        track = {
            Canvas(Modifier.fillMaxWidth().height(14.dp)) {
                drawRoundRect(Brush.horizontalGradient(rainbow), cornerRadius = CornerRadius(size.height / 2, size.height / 2))
            }
        }
    )
}

/** Ползунок фона: от тёмного к светлому, дорожка показывает оба конца в выбранном оттенке. */
@Composable
fun ShadeSlider(hue: Float, value: Float, onValueChange: (Float) -> Unit, modifier: Modifier = Modifier, onValueChangeFinished: (() -> Unit)? = null) {
    val dark = ThemePalette.build(hue, 0f).scheme.background
    val light = ThemePalette.build(hue, 1f).scheme.background
    Slider(
        value = value.coerceIn(0f, 1f), onValueChange = onValueChange, modifier = modifier, valueRange = 0f..1f, onValueChangeFinished = onValueChangeFinished,
        thumb = {
            Canvas(Modifier.size(26.dp)) {
                drawCircle(Color.White, radius = size.minDimension / 2)
                drawCircle(androidx.compose.ui.graphics.lerp(dark, light, value), radius = size.minDimension / 2 - 4.dp.toPx())
            }
        },
        track = {
            Canvas(Modifier.fillMaxWidth().height(14.dp)) {
                drawRoundRect(Brush.horizontalGradient(listOf(dark, light)), cornerRadius = CornerRadius(size.height / 2))
                drawRoundRect(Color.Gray.copy(alpha = 0.5f), cornerRadius = CornerRadius(size.height / 2), style = androidx.compose.ui.graphics.drawscope.Stroke(1.dp.toPx()))
            }
        }
    )
}
