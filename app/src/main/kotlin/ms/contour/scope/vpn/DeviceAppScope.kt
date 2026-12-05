package ms.contour.scope.vpn

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Apps
import androidx.compose.material.icons.rounded.ChevronRight
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import ms.contour.scope.vpn.session.VpnFamily
import ms.contour.scope.vpn.session.VpnSessionManager

internal enum class DeviceAppMode(val title: String) {
    ALL("Все"), ONLY("Только выбранные"), EXCEPT("Все, кроме выбранных")
}

internal data class DeviceAppScope(val mode: DeviceAppMode, val apps: Set<String>) {
    /** Empty restricted lists must not silently widen routing. ALL is always an explicit choice. */
    fun savedSelection(): Pair<Set<String>, Boolean>? = when {
        mode == DeviceAppMode.ALL -> emptySet<String>() to false
        apps.isEmpty() -> null
        else -> apps.toSet() to (mode == DeviceAppMode.EXCEPT)
    }

    companion object {
        fun fromStored(apps: Set<String>, excluded: Boolean) =
            DeviceAppScope(when {
                apps.isEmpty() -> DeviceAppMode.ALL
                excluded -> DeviceAppMode.EXCEPT
                else -> DeviceAppMode.ONLY
            }, apps.toSet())
    }
}

@Composable
internal fun DeviceAppScopeCard(vm: VpnViewModel) {
    val ctx = LocalContext.current
    val slot by VpnSessionManager.state.collectAsStateWithLifecycle()
    val editable = !vm.active && !vm.busy && !(slot.owner?.family == VpnFamily.HOSTS && slot.phase.occupies)
    val scope = DeviceAppScope.fromStored(vm.targets, vm.targetsExcluded)
    var open by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) { vm.loadApps() }
    val label = when (scope.mode) {
        DeviceAppMode.ALL -> "Все приложения"
        DeviceAppMode.ONLY -> if (scope.apps.size == 1) "Только " + vm.appLabel(scope.apps.first()) else "Только выбранные: " + scope.apps.size
        DeviceAppMode.EXCEPT -> "Все, кроме выбранных: " + scope.apps.size
    }
    SoftCard(padding = 12.dp, modifier = Modifier.padding(bottom = 8.dp), onClick = {
        if (editable) open = true else toast(ctx, "Сначала отключите общий профиль")
    }) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            IconBadge(Icons.Rounded.Apps, tones.info, MaterialTheme.colorScheme.surfaceContainerLow, 42.dp)
            Column(Modifier.weight(1f)) {
                Text("Приложения", style = MaterialTheme.typography.titleMedium)
                Text(label, style = MaterialTheme.typography.bodySmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                if (!editable) Text("Для изменения остановите профиль", style = MaterialTheme.typography.labelSmall)
            }
            Icon(Icons.Rounded.ChevronRight, contentDescription = null, tint = MaterialTheme.colorScheme.outline)
        }
    }
    if (open) DeviceAppPicker(vm.apps, scope, editable, { open = false }) {
        if (vm.chooseTargets(it)) open = false
        else toast(ctx, "Сначала отключите общий профиль")
    }
}

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
@Composable
private fun DeviceAppPicker(apps: List<Pair<String, String>>, initial: DeviceAppScope, editable: Boolean,
                            close: () -> Unit, save: (DeviceAppScope) -> Unit) {
    var mode by remember { mutableStateOf(initial.mode) }
    var chosen by remember { mutableStateOf(initial.apps) }
    var query by remember { mutableStateOf("") }
    val present = apps.map { it.first }.toSet()
    val fallback = (initial.apps - present).sorted().map { it to it }
    val shown = (apps + fallback).filter { (pkg, name) ->
        query.isBlank() || name.contains(query.trim(), true) || pkg.contains(query.trim(), true)
    }.sortedByDescending { it.first in initial.apps }
    val current = DeviceAppScope(mode, chosen)
    ModalBottomSheet(onDismissRequest = close, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().fillMaxHeight(.82f).padding(start = 16.dp, end = 16.dp, bottom = 16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Приложения общего профиля", style = MaterialTheme.typography.titleLarge)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                DeviceAppMode.entries.forEach { option ->
                    FilterChip(selected = mode == option, onClick = { mode = option }, label = { Text(option.title) })
                }
            }
            if (mode == DeviceAppMode.ALL) {
                Text("Профиль будет действовать для всех приложений, кроме самого «Контура».", Modifier.weight(1f))
            } else {
                OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Поиск приложения") })
                Text("Отмечено: " + chosen.size, style = MaterialTheme.typography.bodySmall)
                LazyColumn(Modifier.weight(1f).fillMaxWidth()) {
                    items(shown, key = { it.first }) { (pkg, name) ->
                        val toggle = { chosen = if (pkg in chosen) chosen - pkg else chosen + pkg }
                        Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable(onClick = toggle),
                            verticalAlignment = Alignment.CenterVertically) {
                            Checkbox(checked = pkg in chosen, onCheckedChange = null, modifier = Modifier.padding(horizontal = 12.dp))
                            Column(Modifier.weight(1f)) {
                                Text(name, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                if (pkg !in present) Text("Ранее сохранено · $pkg", style = MaterialTheme.typography.bodySmall, maxLines = 1)
                            }
                        }
                    }
                }
                if (chosen.isEmpty()) Text("Отметьте приложение или явно выберите «Все».", style = MaterialTheme.typography.bodySmall)
            }
            Button(onClick = { save(current) }, enabled = editable && current.savedSelection() != null,
                modifier = Modifier.fillMaxWidth()) { Text("Сохранить") }
        }
    }
}
