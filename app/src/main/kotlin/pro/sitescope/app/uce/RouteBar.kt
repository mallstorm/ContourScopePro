package pro.sitescope.app.uce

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
fun RouteBar(area: RoutedArea, modifier: Modifier = Modifier) {
    var route by remember(area) { mutableStateOf(ToolRoutes.route(area)) }
    var actual by remember(area) { mutableStateOf(ToolRoutes.describe(area)) }
    LaunchedEffect(area, route) { while (true) { actual = ToolRoutes.describe(area); delay(3000) } }
    Column(modifier.fillMaxWidth().padding(horizontal = 12.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Picker("Маршрут: ${route.title}", NetworkRoute.entries.toList(), { it.title }) { ToolRoutes.select(area, it); route = it }
            Text(actual, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
        }
        if (route != NetworkRoute.SYSTEM_DEFAULT) Text(area.limits, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, maxLines = 2)
    }
}
