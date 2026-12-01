package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab
import ms.contour.scope.design.HeaderPill
import ms.contour.scope.design.LocalTones
import ms.contour.scope.design.tones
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
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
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
import androidx.compose.material.icons.rounded.Layers
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.QrCodeScanner
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Shield
import androidx.compose.material.icons.rounded.VerifiedUser
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material.icons.rounded.WifiOff
import androidx.compose.material.icons.rounded.Checklist
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextField
import androidx.compose.material3.TextFieldDefaults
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
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** Три пилюли: маршрутизация, сеть и задачи. Нажатие открывает соответствующий экран. */
@Composable
fun StatusPills(state: AppState, modifier: Modifier = Modifier) {
    val routing by rememberRoutingStatus()
    val net by rememberNetLabel()
    val count = rememberActiveTaskCount()
    Row(modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
        HeaderPill(routing.text, if (routing.on) Icons.Rounded.VerifiedUser else Icons.Rounded.Shield, routing.on, Modifier.weight(1.3f)) { state.openRoute(routing.route, routing.tab) }
        HeaderPill(net.text, if (net.connected) Icons.Rounded.Wifi else Icons.Rounded.WifiOff, false, Modifier.weight(1f)) { state.openRoute("wifi") }
        HeaderPill(if (count == 0) "Задачи: нет" else "Задачи: $count ${activeWord(count)}", Icons.Rounded.Checklist, count > 0, Modifier.weight(1.3f)) { state.selectTab(Tab.TASKS) }
    }
}

/** Нижняя панель из четырёх вкладок на тёмном скруглённом основании. */
@Composable
fun BottomBar4(selected: Tab, taskCount: Int, onSelect: (Tab) -> Unit) {
    val t = tones
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp))
            .background(Brush.linearGradient(listOf(t.headerStart, t.headerEnd))).navigationBarsPadding().padding(horizontal = 8.dp, vertical = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        for (tab in Tab.entries.filter { it != Tab.TASKS }) {
            val on = tab == selected
            Column(
                Modifier.weight(1f).heightIn(min = 46.dp).clip(RoundedCornerShape(16.dp))
                    .then(if (on) Modifier.background(Brush.linearGradient(listOf(t.navStart, t.navEnd))) else Modifier)
                    .clickable { onSelect(tab) }.padding(vertical = 4.dp),
                horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center
            ) {
                if (tab == Tab.TASKS && taskCount > 0) {
                    BadgedBox(badge = { Badge { Text(taskCount.toString()) } }) { Icon(tab.icon, null, tint = LocalTones.current.onHeader, modifier = Modifier.size(21.dp)) }
                } else Icon(tab.icon, null, tint = if (on) LocalTones.current.onHeader else LocalTones.current.onHeaderDim, modifier = Modifier.size(21.dp))
                Text(tab.title, color = if (on) LocalTones.current.onHeader else LocalTones.current.onHeaderDim, style = MaterialTheme.typography.labelSmall,
                    fontWeight = if (on) FontWeight.Bold else FontWeight.Medium, maxLines = 1)
            }
        }
    }
}
