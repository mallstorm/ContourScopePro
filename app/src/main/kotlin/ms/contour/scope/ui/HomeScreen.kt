package ms.contour.scope.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.*
import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab

/** Общая рабочая панель. Состояния берутся из приложения, графика работает только как фон. */
@Composable
fun HomeScreen(state: AppState) {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val tasks = rememberActiveTaskCount()
    val routing by rememberRoutingStatus()
    val network by rememberNetLabel()
    var input by rememberSaveable { mutableStateOf("") }
    fun go() { if (!state.open(input)) toast(context, "Введите сайт, IP, подсеть или ссылку"); else input = "" }

    Column(Modifier.fillMaxSize()) {
        AppHeader("Contour Scope Pro", "Сеть и диагностика", logo = true, actions = {
            HeaderMenu(listOf(
                "Настройки и резервная копия" to { state.openRoute("settings") },
                "Диагностика Wi-Fi" to { state.openRoute("wifi") }
            ))
        })

        Column(
            Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 14.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            ConsoleLabel("СОСТОЯНИЕ")
            RouteConsole(routing) { state.openRoute("keys") }
            Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                QuickReading(
                    Icons.Rounded.Wifi, "Подключение", network.text,
                    if (network.connected) tones.good else tones.warn,
                    Modifier.weight(1f).fillMaxHeight()
                ) { state.openRoute("wifi") }
                QuickReading(
                    Icons.Rounded.Checklist, "Фоновые операции", if (tasks > 0) "$tasks" else "Нет задач",
                    if (tasks > 0) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                    Modifier.weight(1f).fillMaxHeight()
                ) { state.selectTab(Tab.TASKS) }
            }

            ConsoleLabel("БЫСТРЫЙ ЗАПУСК", Modifier.padding(top = 4.dp))
            SmartSearchBar(input, { input = it }, "Сайт, IP, сеть или ссылка", onGo = { go() }, scan = true,
                onPaste = { clipboard.getText()?.text?.let { input = it.trim().take(500) } })

            ConsoleLabel("РАБОЧИЕ РАЗДЕЛЫ", Modifier.padding(top = 4.dp))
            val scenarios = listOf(
                Scenario(Icons.Rounded.Language, "Проверить сайт", "SEO, скорость, безопасность", "site"),
                Scenario(Icons.Rounded.Lan, "Моя сеть", "Устройства, порты и подключения", "network"),
                Scenario(Icons.Rounded.LiveTv, "Телевидение", "Каналы и плейлисты", "tv"),
                Scenario(Icons.Rounded.Public, "Узнать IP", "Провайдер, ASN и подсети", "ip")
            )
            val section = RoundedCornerShape(10.dp)
            Column(Modifier.fillMaxWidth().clip(section).background(MaterialTheme.colorScheme.surfaceContainerLowest)
                .border(1.dp, MaterialTheme.colorScheme.outlineVariant, section)) {
                scenarios.forEachIndexed { i, tool ->
                    if (i > 0) HorizontalDivider(Modifier.padding(start = 12.dp, end = 12.dp), color = MaterialTheme.colorScheme.outlineVariant)
                    ScenarioTile(tool, i + 1) { state.openRoute(tool.route) }
                }
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                TextButton(onClick = { state.selectTab(Tab.TOOLS) }, modifier = Modifier.weight(1f)) {
                    Text("Все инструменты", maxLines = 2)
                }
                TextButton(onClick = { state.openRoute("data", 1) }, modifier = Modifier.weight(1f)) {
                    Text("История", maxLines = 2)
                }
            }
        }
    }
}

@Composable
internal fun ConsoleLabel(label: String, modifier: Modifier = Modifier) {
    Text(label, style = MaterialTheme.typography.labelMedium, fontFamily = FontFamily.Monospace,
        color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = modifier)
}

@Composable
private fun RouteConsole(routing: RoutingStatus, onClick: () -> Unit) {
    val shape = RoundedCornerShape(10.dp)
    val colors = MaterialTheme.colorScheme
    val status = if (routing.on) tones.good else if (routing.busy) tones.warn else colors.onSurfaceVariant
    val line = colors.outlineVariant
    val target = colors.primary
    Box(Modifier.fillMaxWidth().clip(shape).background(colors.surfaceContainerLowest)
        .border(1.dp, line, shape).clickable(role = Role.Button, onClick = onClick)) {
        Canvas(Modifier.matchParentSize()) {
            val center = Offset(size.width - 21.dp.toPx(), size.height * 0.66f)
            val step = 11.dp.toPx()
            repeat(5) { i ->
                drawCircle(color = line.copy(alpha = 0.49f), radius = step * (i + 1), center = center, style = Stroke(width = 1.dp.toPx()))
            }
            for (i in 0..6) {
                drawLine(line.copy(alpha = 0.44f), Offset(center.x - step * i, 0f), Offset(center.x - step * i, size.height))
            }
        }
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            IconBadge(Icons.Rounded.AltRoute, target, colors.primaryContainer, 38.dp)
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text("Маршрутизация", style = MaterialTheme.typography.titleLarge)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Dot(status, 7.dp)
                    Spacer(Modifier.width(5.dp))
                    Text(routing.text, style = MaterialTheme.typography.labelMedium, color = status, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                if (routing.detail.isNotBlank()) Text(routing.detail, style = MaterialTheme.typography.bodySmall,
                    color = colors.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Icon(Icons.Rounded.ChevronRight, null, tint = target, modifier = Modifier.size(20.dp))
        }
    }
}

@Composable
private fun QuickReading(icon: ImageVector, title: String, value: String, tint: Color, modifier: Modifier, onClick: () -> Unit) {
    val shape = RoundedCornerShape(8.dp)
    Row(modifier.heightIn(min = 54.dp).clip(shape).background(MaterialTheme.colorScheme.surfaceContainerLow)
        .border(1.dp, MaterialTheme.colorScheme.outlineVariant, shape)
        .clickable(role = Role.Button, onClick = onClick).padding(horizontal = 8.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, tint = tint, modifier = Modifier.size(18.dp))
        Spacer(Modifier.width(6.dp))
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2, overflow = TextOverflow.Ellipsis)
            Text(value, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
    }
}

private class Scenario(val icon: ImageVector, val title: String, val subtitle: String, val route: String)

@Composable
private fun ScenarioTile(s: Scenario, index: Int, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable(role = Role.Button, onClick = onClick).padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically) {
        Text(index.toString().padStart(2, '0'), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.width(8.dp))
        ToolIcon(s.icon, size = 32.dp)
        Spacer(Modifier.width(8.dp))
        Column(Modifier.weight(1f)) {
            Text(s.title, style = MaterialTheme.typography.titleSmall)
            Text(s.subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
        Icon(Icons.Rounded.ChevronRight, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(18.dp))
    }
}
