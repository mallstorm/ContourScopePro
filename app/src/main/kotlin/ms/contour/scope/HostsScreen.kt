package ms.contour.scope

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.tones

/** Hosts: свои адреса сайтов, профили, Xray и применение. Тот же стиль, что у остальных экранов приложения. */
@Composable
fun HostsScreen(m: HostsModel, onBack: () -> Unit) {
    val t = tones
    val vpn = m.vpn
    Column(Modifier.fillMaxSize()) {
        AppHeader("Hosts", "Свои адреса сайтов и системный hosts", onBack = onBack, actions = {
            IconButton(onClick = { m.detect() }, modifier = Modifier.size(40.dp)) { Icon(Icons.Rounded.Refresh, "Проверить доступ заново", tint = t.onHeader) }
        }) {
            Row(Modifier.padding(start = 2.dp, top = 2.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                when {
                    vpn.running -> Pill(if (vpn.mode == "XRAY") "VPN: Hosts + Xray" else "VPN: Hosts", t.good, t.goodSoft, icon = Icons.Rounded.Check)
                    vpn.starting -> Pill("VPN запускается", t.warn, t.warnSoft)
                    vpn.stopping -> Pill("VPN останавливается", t.warn, t.warnSoft)
                    vpn.lifecycle == HostsVpnService.STATE_ERROR -> Pill("Ошибка VPN", t.bad, t.badSoft, icon = Icons.Rounded.Close)
                    else -> Pill("VPN выключен", MaterialTheme.colorScheme.onSurfaceVariant, MaterialTheme.colorScheme.surfaceContainerHigh)
                }
                val c = m.capability
                if (c != null) Pill(if (c.magisk) "Root + Magisk" else if (c.root) "Root" else "Без root", if (c.root) t.info else MaterialTheme.colorScheme.onSurfaceVariant, if (c.root) t.infoSoft else MaterialTheme.colorScheme.surfaceContainerHigh)
            }
        }
        if (m.working.isNotEmpty()) { LinearProgressIndicator(Modifier.fillMaxWidth()); Text(m.working, Modifier.padding(horizontal = 14.dp, vertical = 4.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant) }
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 10.dp, bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            item { SystemCard(m) }
            item { XrayCard(m) }
            item { ProfileCard(m) }
            if (m.entries.isEmpty()) item {
                EmptyState(Icons.Rounded.Dns, "Пока нет ни одной записи", "Запись связывает имя сайта с адресом, как строка в файле hosts. Добавьте её или вставьте готовый блок.")
            }
            items(m.entries, key = { it.id }) { EntryRow(m, it) }
        }
        BottomActions(m)
    }
    HostsDialogs(m)
}

@Composable
private fun SystemCard(m: HostsModel) {
    SoftCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconBadge(Icons.Rounded.Shield, tones.info, tones.infoSoft, 42.dp)
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(m.statusTitle, style = MaterialTheme.typography.titleSmall)
                Text(m.statusDetails, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        Row(Modifier.padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = m::importSystemHosts, Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Icon(Icons.Rounded.Download, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Взять системный", maxLines = 1) }
            OutlinedButton(onClick = m::showBackups, Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Icon(Icons.Rounded.History, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Резервные копии", maxLines = 1) }
        }
    }
}

@Composable
private fun XrayCard(m: HostsModel) {
    val locked = m.vpn.starting || m.vpn.stopping
    SoftCard {
        Text("Hosts + Xray", style = MaterialTheme.typography.titleSmall)
        Text("Весь трафик через выбранный профиль, а ваши адреса сайтов работают внутри того же туннеля.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(Modifier.padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            val names = if (m.xrayList.isEmpty()) listOf("Профили Xray не добавлены") else m.xrayList.map { (if (it.active) "● " else "") + it.name + " · " + it.type }
            Selector(names, m.xrayList.indexOfFirst { it.active }.coerceAtLeast(0), enabled = !locked && m.xrayList.isNotEmpty(), modifier = Modifier.weight(1f), onSelect = m::selectXray)
            IconButton(onClick = { m.editXrayProfile(false) }, enabled = !locked) { Icon(Icons.Rounded.Add, "Добавить профиль") }
            IconButton(onClick = m::xrayMenu, enabled = !locked) { Icon(Icons.Rounded.MoreVert, "Действия с профилем") }
        }
        Text(m.xraySummary, Modifier.padding(top = 4.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = m::testXray, enabled = m.canTestXray, modifier = Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Icon(Icons.Rounded.NetworkCheck, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Проверить сервер", maxLines = 1) }
            OutlinedButton(onClick = m::showDiagnostics, modifier = Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Icon(Icons.Rounded.Description, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Журнал", maxLines = 1) }
        }
    }
}

@Composable
private fun ProfileCard(m: HostsModel) {
    SoftCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            val names = m.profiles.map { (if (it.active) "● " else "") + it.name }
            Selector(names.ifEmpty { listOf("—") }, m.profiles.indexOfFirst { it.id == m.profile?.id }.coerceAtLeast(0), enabled = m.profiles.isNotEmpty(), modifier = Modifier.weight(1f), onSelect = m::selectProfile)
            IconButton(onClick = m::createProfile) { Icon(Icons.Rounded.Add, "Новый профиль") }
            IconButton(onClick = m::profileMenu) { Icon(Icons.Rounded.MoreVert, "Действия с профилем") }
        }
        Text(m.countText, Modifier.padding(top = 4.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = { m.editEntry(null) }, Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Icon(Icons.Rounded.Add, null, Modifier.size(18.dp)); Spacer(Modifier.width(4.dp)); Text("Запись", maxLines = 1) }
            OutlinedButton(onClick = m::bulkPaste, Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Text("Вставить блок", maxLines = 1) }
            OutlinedButton(onClick = m::rawEditor, Modifier.weight(1f), contentPadding = PaddingValues(horizontal = 8.dp)) { Text("Текстом", maxLines = 1) }
        }
    }
}

@Composable
private fun EntryRow(m: HostsModel, e: HostsEntry) {
    var menu by remember { mutableStateOf(false) }
    SoftCard(onClick = { m.editEntry(e) }, padding = 6.dp) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Switch(checked = e.enabled, onCheckedChange = { m.toggleEntry(e, it) }, Modifier.padding(horizontal = 6.dp).scale(0.85f))
            Column(Modifier.weight(1f).padding(vertical = 4.dp)) {
                Text(e.hostnames.joinToString(" "), style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis,
                    color = if (e.enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant)
                Text(e.address, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.primary, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (!e.comment.isNullOrEmpty()) Text(e.comment, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Box {
                IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "Действия с записью") }
                DropdownMenu(menu, { menu = false }) {
                    DropdownMenuItem(text = { Text("Редактировать") }, onClick = { menu = false; m.editEntry(e) })
                    DropdownMenuItem(text = { Text("Копировать строку") }, onClick = { menu = false; m.copyLine(e) })
                    DropdownMenuItem(text = { Text("Дублировать") }, onClick = { menu = false; duplicate(m, e) })
                    DropdownMenuItem(text = { Text("Удалить", color = tones.bad) }, onClick = { menu = false; m.confirmDeleteEntry(e) })
                }
            }
        }
    }
}

private fun duplicate(m: HostsModel, e: HostsEntry) {
    val c = HostsEntry(); c.profileId = e.profileId; c.position = e.position; c.enabled = e.enabled; c.address = e.address
    c.hostnames.addAll(e.hostnames); c.comment = (e.comment + " копия").trim(); c.source = e.source
    m.store.saveEntry(c); m.reloadEntries()
}

/** Главное действие всегда под рукой; редкие — в меню «⋮». */
@Composable
private fun BottomActions(m: HostsModel) {
    val vpn = m.vpn
    var more by remember { mutableStateOf(false) }
    Surface(color = MaterialTheme.colorScheme.surfaceContainerLow, shadowElevation = 6.dp, shape = RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp)) {
        Row(Modifier.navigationBarsPadding().padding(horizontal = 12.dp, vertical = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            Button(onClick = m::chooseApplyMode, enabled = !vpn.busy && m.profile != null, modifier = Modifier.weight(1f).height(48.dp)) {
                Text(when { vpn.starting -> "Запуск…"; vpn.running -> "VPN активен"; vpn.stopping -> "Остановка…"; else -> "Применить" }, maxLines = 1)
            }
            if (vpn.starting || vpn.running) OutlinedButton(onClick = m::stopVpn, Modifier.height(48.dp), colors = ButtonDefaults.outlinedButtonColors(contentColor = tones.bad)) {
                Text(if (vpn.starting) "Отменить" else "Отключить", maxLines = 1)
            }
            Box {
                IconButton(onClick = { more = true }, Modifier.size(48.dp)) { Icon(Icons.Rounded.MoreVert, "Ещё") }
                DropdownMenu(more, { more = false }) {
                    DropdownMenuItem(text = { Text("Проверить записи") }, leadingIcon = { Icon(Icons.Rounded.TaskAlt, null) }, onClick = { more = false; m.showValidation() })
                    DropdownMenuItem(text = { Text("Предпросмотр файла") }, leadingIcon = { Icon(Icons.Rounded.Visibility, null) }, onClick = { more = false; m.preview() })
                    DropdownMenuItem(text = { Text("Импорт из файла") }, leadingIcon = { Icon(Icons.Rounded.FileOpen, null) }, onClick = { more = false; m.openImport() })
                    DropdownMenuItem(text = { Text("Экспорт .hosts") }, leadingIcon = { Icon(Icons.Rounded.IosShare, null) }, onClick = { more = false; m.openExport(m.exportText()) })
                }
            }
        }
    }
}

@Composable
private fun Selector(options: List<String>, selected: Int, enabled: Boolean, modifier: Modifier = Modifier, onSelect: (Int) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box(modifier) {
        Row(
            Modifier.fillMaxWidth().height(46.dp).clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainer)
                .clickable(enabled = enabled) { open = true }.padding(start = 14.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically
        ) {
            Text(options.getOrElse(selected) { "" }, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis,
                color = if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant)
            Icon(Icons.Rounded.ArrowDropDown, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        DropdownMenu(open, { open = false }) { options.forEachIndexed { i, s -> DropdownMenuItem(text = { Text(s) }, onClick = { open = false; onSelect(i) }) } }
    }
}

// ------------------------------------------------------------------ окна

@Composable
private fun HostsDialogs(m: HostsModel) {
    when (val d = m.dialog) {
        null -> Unit
        is HostsDialog.Info -> AlertDialog(onDismissRequest = { m.dialog = null }, title = { Text(d.title) }, text = { Column(Modifier.verticalScroll(rememberScrollState())) { Text(d.text) } },
            confirmButton = { TextButton(onClick = { m.dialog = null }) { Text("Закрыть") } },
            dismissButton = d.neutral?.let { n -> { TextButton(onClick = { m.dialog = null; n.second() }) { Text(n.first) } } })
        is HostsDialog.Confirm -> AlertDialog(onDismissRequest = { m.dialog = null; d.onCancel?.invoke() }, title = { Text(d.title) }, text = { Column(Modifier.verticalScroll(rememberScrollState())) { Text(d.text) } },
            confirmButton = { TextButton(onClick = { m.dialog = null; d.onOk() }) { Text(d.ok) } },
            dismissButton = { Row { d.neutral?.let { n -> TextButton(onClick = { m.dialog = null; n.second() }) { Text(n.first) } }; TextButton(onClick = { m.dialog = null; d.onCancel?.invoke() }) { Text("Отмена") } } })
        is HostsDialog.Choice -> AlertDialog(onDismissRequest = { m.dialog = null }, title = { Text(d.title) },
            text = { Column(Modifier.verticalScroll(rememberScrollState())) {
                if (d.text != null) Text(d.text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(bottom = 8.dp))
                d.items.forEach { (label, action) -> Text(label, Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable { action() }.padding(horizontal = 8.dp, vertical = 12.dp), style = MaterialTheme.typography.bodyLarge) }
            } },
            confirmButton = { TextButton(onClick = { m.dialog = null }) { Text("Закрыть") } })
        is HostsDialog.Input -> {
            var value by remember(d) { mutableStateOf(d.initial) }
            AlertDialog(onDismissRequest = { m.dialog = null }, title = { Text(d.title) },
                text = { Column(Modifier.verticalScroll(rememberScrollState())) {
                    if (d.text != null) Text(d.text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(bottom = 8.dp))
                    OutlinedTextField(value, { value = it }, Modifier.fillMaxWidth(), singleLine = !d.multiline, minLines = if (d.multiline) 8 else 1, shape = RoundedCornerShape(14.dp),
                        placeholder = { Text(d.hint, fontFamily = if (d.multiline) FontFamily.Monospace else null) },
                        textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = if (d.multiline) FontFamily.Monospace else null))
                } },
                confirmButton = { TextButton(onClick = { d.onOk(value) }) { Text(d.ok) } },
                dismissButton = { TextButton(onClick = { m.dialog = null }) { Text("Отмена") } })
        }
        is HostsDialog.EntryEditor -> {
            val s = d.source
            var address by remember(d) { mutableStateOf(s?.address ?: "") }
            var hosts by remember(d) { mutableStateOf(s?.hostnames?.joinToString(" ") ?: "") }
            var comment by remember(d) { mutableStateOf(s?.comment ?: "") }
            var enabled by remember(d) { mutableStateOf(s?.enabled ?: true) }
            AlertDialog(onDismissRequest = { m.dialog = null }, title = { Text(if (s == null) "Новая запись" else "Запись hosts") },
                text = { Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(address, { address = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("IP-адрес") }, placeholder = { Text("128.0.3.22 или IPv6") }, shape = RoundedCornerShape(14.dp))
                    OutlinedTextField(hosts, { hosts = it }, Modifier.fillMaxWidth(), label = { Text("Имена сайтов через пробел") }, placeholder = { Text("sige.ru www.sige.ru") }, shape = RoundedCornerShape(14.dp))
                    OutlinedTextField(comment, { comment = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Комментарий") }, shape = RoundedCornerShape(14.dp))
                    Row(verticalAlignment = Alignment.CenterVertically) { Text("Запись включена", Modifier.weight(1f)); Switch(enabled, { enabled = it }) }
                } },
                confirmButton = { TextButton(onClick = { m.saveEntry(s, address, hosts, comment, enabled) }) { Text("Сохранить") } },
                dismissButton = { TextButton(onClick = { m.dialog = null }) { Text("Отмена") } })
        }
        is HostsDialog.Viewer -> AlertDialog(onDismissRequest = { m.dialog = null }, title = { Text(d.title) },
            text = { SelectionContainer { Text(d.text, Modifier.verticalScroll(rememberScrollState()), style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace) } },
            confirmButton = { Row { d.neutral?.let { n -> TextButton(onClick = { m.dialog = null; n.second() }) { Text(n.first) } }; d.action?.let { a -> TextButton(onClick = a.second) { Text(a.first) } }; TextButton(onClick = { m.dialog = null }) { Text("Закрыть") } } })
    }
    m.notice?.let { n -> AlertDialog(onDismissRequest = { m.notice = null }, title = { Text(n.title) }, text = { Column(Modifier.verticalScroll(rememberScrollState())) { Text(n.text) } }, confirmButton = { TextButton(onClick = { m.notice = null }) { Text("Закрыть") } }) }
}
