package ms.contour.scope.uce

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay

/** Компактная строка выбора маршрута с фактическим состоянием. */
@Composable
fun RouteBar(area: RoutedArea, modifier: Modifier = Modifier, stacked: Boolean = false) {
    var route by remember(area) { mutableStateOf(ToolRoutes.route(area)) }
    var actual by remember(area) { mutableStateOf(ToolRoutes.describe(area)) }
    LaunchedEffect(area, route) { while (true) { actual = ToolRoutes.describe(area); delay(3000) } }
    val selector: @Composable () -> Unit = {
        Picker("Маршрут: ${route.title}", NetworkRoute.entries.toList(), { it.title }) { ToolRoutes.select(area, it); route = it }
    }
    val status: @Composable (Modifier) -> Unit = { layout ->
        Text(actual, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = if (stacked) 4 else 2, overflow = TextOverflow.Ellipsis, modifier = layout)
    }
    Column(modifier.fillMaxWidth().padding(horizontal = if (stacked) 0.dp else 12.dp)) {
        if (stacked) {
            selector()
            status(Modifier.fillMaxWidth())
        } else {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                selector()
                status(Modifier.weight(1f))
            }
        }
        if (route != NetworkRoute.SYSTEM_DEFAULT) Text(area.limits, style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.outline, maxLines = if (stacked) 4 else 2)
    }
}
