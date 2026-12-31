package ms.contour.scope.uce

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.tones

/** Верхняя панель маршрутов: состояние туннеля и главная кнопка. */
@Composable
internal fun RoutesHero(title: String, message: String, running: Boolean, healthy: Boolean, alarm: Boolean, primary: String?, primaryEnabled: Boolean,
                        onPrimary: () -> Unit, onStop: () -> Unit, onRecords: () -> Unit, menu: @Composable () -> Unit) {
    val t = tones
    Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(22.dp)).background(Brush.linearGradient(listOf(t.heroStart, t.heroEnd)))
        .padding(start = 14.dp, end = 10.dp, top = 4.dp, bottom = 10.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(Modifier.size(10.dp).clip(CircleShape).background(when { alarm -> Color(0xFFFF8A7D); healthy -> t.aqua; else -> Color.White.copy(alpha = 0.45f) }))
            Text(title, Modifier.weight(1f), color = Color.White, style = MaterialTheme.typography.titleMedium, maxLines = 1)
            TextButton(onClick = onRecords) { Text("Записи и TLS", color = Color.White, maxLines = 1) }
            menu()
        }
        Text(message, color = if (alarm) Color(0xFFFFD0C9) else Color.White.copy(alpha = 0.86f), style = MaterialTheme.typography.bodySmall)
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            val actionSize = Modifier.weight(1f).height(44.dp)
            if (running) OutlinedButton(onClick = onStop, modifier = actionSize,
                colors = ButtonDefaults.outlinedButtonColors(contentColor = Color.White)) { Text("Выключить") }
            if (primary != null) Button(onClick = onPrimary, enabled = primaryEnabled, modifier = actionSize,
                colors = ButtonDefaults.buttonColors(containerColor = t.aqua, contentColor = t.onAqua,
                    disabledContainerColor = Color.White.copy(alpha = 0.16f), disabledContentColor = Color.White.copy(alpha = 0.7f))) { Text(primary) }
        }
    }
}
