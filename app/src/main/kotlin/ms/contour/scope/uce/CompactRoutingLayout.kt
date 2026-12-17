package ms.contour.scope.uce

import androidx.compose.material3.LocalMinimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalViewConfiguration
import androidx.compose.ui.platform.ViewConfiguration
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.TextUnit

private const val ROUTING_SCALE = 0.90f

/** Compact layout metrics for Routing only; don't scale the system bars or other screens. */
@Composable
internal fun CompactRoutingLayout(content: @Composable () -> Unit) {
    val baseDensity = LocalDensity.current
    val baseConfig = LocalViewConfiguration.current
    val materialTouchSize = LocalMinimumInteractiveComponentSize.current
    val compactDensity = remember(baseDensity) {
        object : Density {
            override val density = baseDensity.density * ROUTING_SCALE
            override val fontScale = baseDensity.fontScale

            // Keep the platform's font-scaling behavior, including large Android font sizes.
            override fun TextUnit.toDp(): Dp = with(baseDensity) { this@toDp.toDp() }
            override fun Dp.toSp(): TextUnit = with(baseDensity) { this@toSp.toSp() }
        }
    }
    val touchConfig = remember(baseConfig) {
        object : ViewConfiguration by baseConfig {
            override val minimumTouchTargetSize = DpSize(
                baseConfig.minimumTouchTargetSize.width / ROUTING_SCALE,
                baseConfig.minimumTouchTargetSize.height / ROUTING_SCALE
            )
        }
    }
    CompositionLocalProvider(
        LocalDensity provides compactDensity,
        LocalViewConfiguration provides touchConfig,
        LocalMinimumInteractiveComponentSize provides (materialTouchSize / ROUTING_SCALE),
        content = content
    )
}
