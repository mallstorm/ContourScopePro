package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab
import ms.contour.scope.design.HeaderPill
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.HorizontalDivider
import androidx.compose.ui.semantics.Role
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Shield
import androidx.compose.material.icons.rounded.VerifiedUser
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material.icons.rounded.WifiOff
import androidx.compose.material.icons.rounded.Checklist
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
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

/** Приборная панель: состояние вкладки показано и цветом, и риской над значком. */
@Composable
fun BottomBar4(selected: Tab, taskCount: Int, onSelect: (Tab) -> Unit) {
    val c = MaterialTheme.colorScheme
    Column(Modifier.fillMaxWidth().background(c.surfaceContainerLowest)) {
        HorizontalDivider(color = c.outlineVariant)
        Row(Modifier.fillMaxWidth().navigationBarsPadding().selectableGroup().padding(horizontal = 4.dp, vertical = 2.dp)) {
            for (tab in Tab.entries) {
                val on = tab == selected
                val labelColor = if (on) c.onPrimaryContainer else c.onSurfaceVariant
                val shape = RoundedCornerShape(8.dp)
                Column(
                    Modifier.weight(1f).heightIn(min = 52.dp).clip(shape)
                        .then(if (on) Modifier.background(c.primaryContainer) else Modifier)
                        .selectable(selected = on, role = Role.Tab, onClick = { onSelect(tab) }).padding(vertical = 4.dp, horizontal = 2.dp),
                    horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center
                ) {
                    Box(Modifier.width(16.dp).height(2.dp).background(if (on) c.primary else Color.Transparent))
                    Spacer(Modifier.height(3.dp))
                    if (tab == Tab.TASKS && taskCount > 0) {
                        BadgedBox(badge = { Badge { Text(if (taskCount > 99) "99+" else taskCount.toString()) } }) {
                            Icon(tab.icon, null, tint = labelColor, modifier = Modifier.size(19.dp))
                        }
                    } else Icon(tab.icon, null, tint = labelColor, modifier = Modifier.size(19.dp))
                    Text(tab.title, color = labelColor, style = MaterialTheme.typography.labelSmall,
                        fontWeight = if (on) FontWeight.Bold else FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
    }
}
