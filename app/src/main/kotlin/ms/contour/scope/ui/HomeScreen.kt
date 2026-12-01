package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.HeaderMenu
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.SmartSearchBar
import ms.contour.scope.design.ToolIcon
import ms.contour.scope.design.open
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle

/**
 * Главная: поиск и крупные сценарии, которые отвечают на вопрос
 * «что вы хотите сделать». Всё остальное — на вкладке «Инструменты».
 */
@Composable
fun HomeScreen(state: AppState) {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val tasks = rememberActiveTaskCount()
    var input by remember { mutableStateOf("") }
    fun go() { if (!state.open(input)) toast(context, "Введите сайт, IP, подсеть или ссылку"); else input = "" }

    Column(Modifier.fillMaxSize()) {
        AppHeader("Contour Scope Pro", "", logo = true,
            actions = { HeaderMenu(listOf("Настройки и резервная копия" to { state.openRoute("settings") }, "Диагностика Wi-Fi" to { state.openRoute("wifi") })) })

        Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 14.dp).padding(top = 12.dp, bottom = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            SmartSearchBar(input, { input = it }, "Сайт, IP, сеть или ссылка", onGo = { go() }, scan = true,
                onPaste = { clipboard.getText()?.text?.let { input = it.trim().take(500) } })

            val appRoutes by ms.contour.scope.uce.AppRouteService.state.collectAsStateWithLifecycle()
            if (appRoutes.phase != ms.contour.scope.uce.AppRoutesPhase.OFF && appRoutes.phase != ms.contour.scope.uce.AppRoutesPhase.ERROR)
                AppRoutesHero(appRoutes, onOpen = { state.openRoute("keys") }, onStop = { ms.contour.scope.vpn.session.VpnSessionManager.stopAppRoutes(context) })

            val tiles = listOf(
                Scenario(Icons.Rounded.AltRoute, "Маршрутизация", "Приложения, VPN и серверы") { state.openRoute("keys") },
                Scenario(Icons.Rounded.Language, "Проверить сайт", "SEO, скорость, безопасность") { state.openRoute("site") },
                Scenario(Icons.Rounded.Lan, "Моя сеть", "Кто подключён и что открыто") { state.openRoute("network") },
                Scenario(Icons.Rounded.LiveTv, "Телевидение", "Каналы и плейлисты") { state.openRoute("tv") },
                Scenario(Icons.Rounded.Public, "Узнать IP", "Страна, провайдер, подсети") { state.openRoute("ip") }
            )
            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                // «Маршрутизация» — во всю ширину, остальные по две в ряд.
                (listOf(tiles.take(1)) + tiles.drop(1).chunked(2)).forEach { pair ->
                    Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        pair.forEach { ScenarioTile(it, Modifier.weight(1f).fillMaxHeight()) }
                    }
                }
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                OutlinedButton(onClick = { state.selectTab(Tab.TOOLS) }, modifier = Modifier.weight(1f).heightIn(min = 48.dp)) { Icon(Icons.Rounded.Apps, null, Modifier.size(20.dp)); Spacer(Modifier.width(8.dp)); Text("Все инструменты") }
                if (tasks > 0) Button(onClick = { state.openRoute("tasks") }, modifier = Modifier.weight(1f).heightIn(min = 48.dp)) { Icon(Icons.Rounded.Layers, null, Modifier.size(20.dp)); Spacer(Modifier.width(8.dp)); Text("Задачи · $tasks") }
                else OutlinedButton(onClick = { state.openRoute("data", 1) }, modifier = Modifier.weight(1f).heightIn(min = 48.dp)) { Icon(Icons.Rounded.History, null, Modifier.size(20.dp)); Spacer(Modifier.width(8.dp)); Text("История") }
            }
        }
    }
}

/** Пока работают маршруты по приложениям, главная кнопка управляет ими, а не запускает поверх другой VPN. */
@Composable
private fun AppRoutesHero(routes: ms.contour.scope.uce.AppRoutesState, onOpen: () -> Unit, onStop: () -> Unit) {
    val t = tones
    val blocked = routes.phase == ms.contour.scope.uce.AppRoutesPhase.BLOCKED
    Row(
        Modifier.fillMaxWidth().heightIn(min = 84.dp).shadow(2.dp, RoundedCornerShape(20.dp)).clip(RoundedCornerShape(20.dp))
            .background(if (blocked) t.badSoft else t.goodSoft).clickable(onClick = onOpen).padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        IconBadge(Icons.Rounded.Shield, if (blocked) t.bad else t.good, MaterialTheme.colorScheme.surfaceContainerLow, 48.dp)
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text("Маршруты приложений", style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(routes.phase.title, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        Spacer(Modifier.width(8.dp))
        Button(onClick = onStop, modifier = Modifier.height(46.dp), colors = ButtonDefaults.buttonColors(containerColor = t.bad)) { Text("Выключить") }
    }
}

private class Scenario(val icon: ImageVector, val title: String, val sub: String, val onClick: () -> Unit)

@Composable
private fun ScenarioTile(s: Scenario, modifier: Modifier) {
    Column(
        modifier.shadow(1.dp, RoundedCornerShape(20.dp)).clip(RoundedCornerShape(20.dp)).background(MaterialTheme.colorScheme.surfaceContainerLowest)
            .clickable(onClick = s.onClick).padding(12.dp),
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center
    ) {
        ToolIcon(s.icon, size = 46.dp)
        Spacer(Modifier.height(8.dp))
        Text(s.title, style = MaterialTheme.typography.titleMedium, textAlign = TextAlign.Center)
        Text(s.sub, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center, maxLines = 2, overflow = TextOverflow.Ellipsis)
    }
}
