package ms.contour.scope.vpn

import ms.contour.scope.design.ContourSheet
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Apps
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.SearchOff
import androidx.compose.material.icons.rounded.ChevronRight
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ms.contour.scope.design.AppIcon
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.SheetFooter
import ms.contour.scope.design.SheetHeading
import ms.contour.scope.design.SheetSearch
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import ms.contour.scope.vpn.session.VpnFamily
import ms.contour.scope.vpn.session.VpnSessionManager

internal enum class DeviceAppMode(val label: String, val explanation: String) {
    ALL("Все", "Все приложения пойдут через VPN. Сам «Контур» не включается."),
    ONLY("Только эти", "Через VPN пойдут только отмеченные приложения."),
    EXCEPT("Кроме этих", "Отмеченные приложения пойдут напрямую, остальные через VPN.")
}

internal data class DeviceAppScope(val mode: DeviceAppMode, val apps: Set<String>) {
    /** Empty restricted lists must not silently widen routing. ALL is always an explicit choice. */
    fun savedSelection(): Pair<Set<String>, Boolean>? = when {
        mode == DeviceAppMode.ALL -> emptySet<String>() to false
        apps.isEmpty() -> null
        else -> apps.toSet() to (mode == DeviceAppMode.EXCEPT)
    }

    fun compactLabel(): String = when(mode) {
        DeviceAppMode.ALL -> "Все"
        DeviceAppMode.ONLY -> "Только: ${apps.size}"
        DeviceAppMode.EXCEPT -> "Кроме: ${apps.size}"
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

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun DeviceAppPicker(
    apps: List<Pair<String, String>>,
    initial: DeviceAppScope,
    editable: Boolean,
    close: () -> Unit,
    save: (DeviceAppScope) -> Unit
) {
    ContourSheet(onDismissRequest = close, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        DeviceAppPickerContent(apps, initial, editable, close, save, Modifier.fillMaxHeight(.90f))
    }
}

@Composable
internal fun DeviceAppPickerContent(
    apps: List<Pair<String, String>>,
    initial: DeviceAppScope,
    editable: Boolean,
    close: () -> Unit,
    save: (DeviceAppScope) -> Unit,
    modifier: Modifier = Modifier
) {
    var mode by rememberSaveable { mutableStateOf(initial.mode) }
    var chosenList by rememberSaveable { mutableStateOf(ArrayList(initial.apps)) }
    var query by rememberSaveable { mutableStateOf("") }
    val chosen = remember(chosenList) { chosenList.toSet() }
    val present = remember(apps) { apps.mapTo(HashSet()) { it.first } }
    val ordered = remember(apps, initial.apps) {
        val saved = (initial.apps - present).sorted().map { it to it }
        (apps + saved).sortedByDescending { it.first in initial.apps }
    }
    val shown = remember(ordered, query) {
        val term = query.trim()
        if (term.isEmpty()) ordered else ordered.filter { (pkg, name) ->
            name.contains(term, ignoreCase = true) || pkg.contains(term, ignoreCase = true)
        }
    }
    val current = DeviceAppScope(mode, chosen)
    val colors = MaterialTheme.colorScheme
    Column(modifier.fillMaxWidth()) {
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 10.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)) {
            item {
                Column(Modifier.padding(bottom = 6.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    SheetHeading("Приложения", "Общий профиль VPN", Icons.Rounded.Apps, close)
                    ScopeModes(mode, enabled = editable, onMode = { mode = it })
                    Text(mode.explanation, Modifier.padding(horizontal = 2.dp), style = MaterialTheme.typography.bodySmall,
                        color = colors.onSurfaceVariant)
                    if (mode != DeviceAppMode.ALL) SheetSearch(query, { query = it })
                }
            }
            if (mode != DeviceAppMode.ALL) {
                if (shown.isEmpty()) item {
                    Column(Modifier.fillMaxWidth().padding(vertical = 22.dp, horizontal = 12.dp),
                        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Icon(Icons.Rounded.SearchOff, null, tint = colors.onSurfaceVariant)
                        Text(if (query.isBlank()) "Нет доступных приложений" else "Ничего не найдено",
                            style = MaterialTheme.typography.titleSmall)
                        if (query.isNotBlank()) Text("Попробуйте другое название или имя пакета.",
                            textAlign = TextAlign.Center, style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant)
                    }
                }
                items(shown, key = { it.first }) { (pkg, name) ->
                    ScopeAppRow(pkg, name, pkg in chosen, pkg !in present, editable) {
                        chosenList = ArrayList(if (pkg in chosen) chosen - pkg else chosen + pkg)
                    }
                }
            }
        }
        SheetFooter {
            Text(
                when {
                    !editable -> "Остановите общий профиль, чтобы изменить список"
                    mode == DeviceAppMode.ALL -> "Действует для всех приложений"
                    chosen.isEmpty() -> "Отметьте хотя бы одно приложение"
                    mode == DeviceAppMode.EXCEPT -> "Напрямую: ${chosen.size}"
                    else -> "Через VPN: ${chosen.size}"
                },
                Modifier.padding(horizontal = 2.dp), style = MaterialTheme.typography.labelMedium, color = colors.onSurfaceVariant
            )
            Button(onClick = { save(current) }, enabled = editable && current.savedSelection() != null,
                modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp), shape = RoundedCornerShape(14.dp)) {
                Text("Сохранить")
            }
        }
    }
}

@Composable
private fun ScopeModes(mode: DeviceAppMode, enabled: Boolean, onMode: (DeviceAppMode) -> Unit) {
    val colors = MaterialTheme.colorScheme
    Surface(shape = RoundedCornerShape(17.dp), color = colors.surfaceContainer) {
        Row(Modifier.fillMaxWidth().selectableGroup().padding(3.dp), horizontalArrangement = Arrangement.spacedBy(3.dp)) {
            DeviceAppMode.entries.forEach { option ->
                val active = mode == option
                val shape = RoundedCornerShape(14.dp)
                Surface(Modifier.weight(1f), shape = shape,
                    color = if (active) colors.primaryContainer else colors.surfaceContainer,
                    contentColor = if (active) colors.onPrimaryContainer else colors.onSurfaceVariant) {
                    Box(Modifier.fillMaxWidth().selectable(active, enabled = enabled, role = Role.RadioButton) { onMode(option) }
                        .heightIn(min = 48.dp).padding(horizontal = 4.dp, vertical = 6.dp), contentAlignment = Alignment.Center) {
                        Text(option.label, textAlign = TextAlign.Center, style = MaterialTheme.typography.labelLarge)
                    }
                }
            }
        }
    }
}

@Composable
private fun ScopeAppRow(pkg: String, name: String, selected: Boolean, restored: Boolean, enabled: Boolean, onToggle: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    Surface(shape = RoundedCornerShape(14.dp),
        color = if (selected) colors.primaryContainer else colors.surfaceContainerLowest,
        contentColor = if (selected) colors.onPrimaryContainer else colors.onSurface) {
        Row(Modifier.fillMaxWidth().toggleable(selected, enabled = enabled, role = Role.Checkbox) { onToggle() }
            .heightIn(min = 52.dp).padding(horizontal = 10.dp, vertical = 6.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
            AppIcon(pkg, name, 34.dp)
            Column(Modifier.weight(1f)) {
                Text(name, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                if (restored || pkg != name) Text(if (restored) "Сохранено ранее" else pkg,
                    style = MaterialTheme.typography.bodySmall, color = LocalContentColor.current.copy(alpha = .78f),
                    maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Surface(shape = CircleShape, color = if (selected) colors.primary else colors.surfaceContainerLowest,
                border = if (selected) null else androidx.compose.foundation.BorderStroke(1.dp, colors.outline)) {
                Box(Modifier.size(23.dp), contentAlignment = Alignment.Center) {
                    if (selected) Icon(Icons.Rounded.Check, null, Modifier.size(15.dp), tint = colors.onPrimary)
                }
            }
        }
    }
}
