package ms.contour.scope.uce

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.SoftCard
import java.util.UUID

internal fun stamp(at: Long): String = if (at <= 0) "—" else java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT, java.text.DateFormat.SHORT).format(at)

private enum class SettingsSection(val title: String) {
    GATEWAY("Шлюз"), SCAN("Проверка"), TARGETS("Тестовые адреса"), ROUTES("Маршруты")
}

@Composable
internal fun UceSettingsTab(engine: UceEngine) {
    var selected by rememberSaveable { mutableStateOf(SettingsSection.GATEWAY.name) }
    val section = SettingsSection.entries.firstOrNull { it.name == selected } ?: SettingsSection.GATEWAY
    val holder = rememberSaveableStateHolder()
    Column(Modifier.fillMaxSize()) {
        Column(
            Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, top = 8.dp).selectableGroup(),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            SettingsSection.entries.chunked(2).forEach { row ->
                Row(
                    Modifier.fillMaxWidth().height(IntrinsicSize.Min),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    row.forEach { tab ->
                        val current = section == tab
                        val colors = MaterialTheme.colorScheme
                        Surface(
                            modifier = Modifier.weight(1f).fillMaxHeight()
                                .selectable(selected = current, role = Role.Tab, onClick = { selected = tab.name }),
                            shape = CircleShape,
                            color = if (current) colors.secondaryContainer else colors.surface,
                            contentColor = if (current) colors.onSecondaryContainer else colors.onSurface,
                            border = BorderStroke(1.dp, if (current) colors.secondaryContainer else colors.outline)
                        ) {
                            Box(
                                Modifier.heightIn(min = 48.dp).padding(horizontal = 10.dp, vertical = 8.dp),
                                contentAlignment = Alignment.Center
                            ) {
                                Text(tab.title, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center)
                            }
                        }
                    }
                }
            }
        }
        HorizontalDivider(Modifier.padding(horizontal = 12.dp, vertical = 4.dp))
        Box(Modifier.weight(1f).fillMaxWidth()) {
            holder.SaveableStateProvider(section.name) {
                when (section) {
                    SettingsSection.GATEWAY -> GatewaySettings(engine)
                    SettingsSection.SCAN -> ScanSettings(engine)
                    SettingsSection.TARGETS -> TargetSettings(engine)
                    SettingsSection.ROUTES -> RouteSettings()
                }
            }
        }
    }
}

@Composable
private fun SettingsPage(content: LazyListScope.() -> Unit) =
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp), content = content)

@Composable
private fun SettingsCard(title: String, subtitle: String? = null, content: @Composable ColumnScope.() -> Unit = {}) {
    SoftCard(padding = 12.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(title, style = MaterialTheme.typography.titleMedium)
                if (subtitle != null) Note(subtitle)
            }
            content()
        }
    }
}

@Composable
private fun Note(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
private fun Field(value: String, label: String, onValue: (String) -> Unit, modifier: Modifier = Modifier.fillMaxWidth()) =
    OutlinedTextField(value, onValue, modifier, label = { Text(label) }, singleLine = true)

@Composable
private fun SettingsSwitch(title: String, detail: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleSmall)
            Note(detail)
        }
        Switch(checked, onChange, Modifier.semantics { contentDescription = title })
    }
}

@Composable
private fun GatewaySettings(engine: UceEngine) {
    val io = rememberIo()
    val start = remember { engine.config.gateway }
    var http by rememberSaveable { mutableStateOf(start.httpPort.toString()) }
    var socks by rememberSaveable { mutableStateOf(start.socksPort.toString()) }
    var lan by rememberSaveable { mutableStateOf(start.lan) }
    var user by remember { mutableStateOf(start.user) }
    var password by remember { mutableStateOf(start.password) }
    SettingsPage {
        item("ports") {
            SettingsCard("Порты шлюза", "SOCKS5 передаёт TCP. UDP ASSOCIATE не поддерживается.") {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Field(http, "HTTP", { http = it }, Modifier.weight(1f))
                    Field(socks, "SOCKS5", { socks = it }, Modifier.weight(1f))
                }
            }
        }
        item("access") {
            SettingsCard("Доступ и авторизация") {
                SettingsSwitch("Доступ из локальной сети", "Если выключено, шлюз доступен только на этом телефоне.", lan) { lan = it }
                Field(user, "Логин", { user = it })
                OutlinedTextField(password, { password = it }, Modifier.fillMaxWidth(), label = { Text("Пароль") },
                    singleLine = true, visualTransformation = PasswordVisualTransformation())
            }
        }
        item("save") {
            Button(modifier = Modifier.fillMaxWidth(), onClick = {
                val values = GatewayConfigInput(http, socks, lan, user, password)
                io {
                    val a = requireNotNull(values.http.toIntOrNull()?.takeIf { it in 1024..65535 }) { "Порт: 1024–65535" }
                    val b = requireNotNull(values.socks.toIntOrNull()?.takeIf { it in 1024..65535 }) { "Порт: 1024–65535" }
                    require(a != b) { "Порты должны различаться" }
                    require(!values.lan || (values.user.length >= 3 && values.password.length >= 8)) { "Для сети нужны логин (от 3) и пароль (от 8 символов)" }
                    engine.config.gateway = GatewayConfig(a, b, values.lan, values.user, values.password)
                    "Сохранено. Применится при следующем подключении."
                }
            }) { Text("Сохранить") }
        }
    }
}

private class GatewayConfigInput(val http: String, val socks: String, val lan: Boolean, val user: String, val password: String)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ScanSettings(engine: UceEngine) {
    val context = LocalContext.current
    var timeout by remember { mutableIntStateOf(engine.config.timeoutMs) }
    var proxy by remember { mutableFloatStateOf(engine.config.customProxy.toFloat()) }
    var xray by remember { mutableFloatStateOf(engine.config.customXray.toFloat()) }
    var background by remember { mutableStateOf(engine.config.backgroundRecheck) }
    SettingsPage {
        item("timeout") {
            SettingsCard("Таймаут одного шага", "Сколько ждать ответа на одном этапе проверки.") {
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    listOf(4_000, 6_000, 10_000, 15_000).forEach { value ->
                        FilterChip(selected = timeout == value, onClick = { timeout = value; engine.config.timeoutMs = value },
                            label = { Text("${value / 1_000} с") })
                    }
                }
            }
        }
        item("workers") {
            SettingsCard("Параллельные проверки", "Эти значения действуют в режиме «Пользовательский» в сканере.") {
                CompactLimit("HTTP и SOCKS", proxy, 1..96, { proxy = it }) { engine.config.customProxy = proxy.toInt() }
                HorizontalDivider()
                CompactLimit("Xray", xray, 1..12, { xray = it }) { engine.config.customXray = xray.toInt() }
                Note("Предел для sing-box: ${maxOf(1, xray.toInt() / 2)}. При нагреве или низком заряде приложение может снизить нагрузку.")
            }
        }
        item("background") {
            SettingsCard("Автоматическая проверка") {
                SettingsSwitch(
                    "Фоновая перепроверка",
                    "Примерно раз в 30 минут по Wi-Fi, когда заряда достаточно. Android может отложить запуск.",
                    background
                ) { on ->
                    background = on
                    engine.config.backgroundRecheck = on
                    UceRecheckWorker.schedule(context, on)
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun CompactLimit(label: String, value: Float, range: IntRange, onDrag: (Float) -> Unit, onCommit: () -> Unit) {
    val accent = MaterialTheme.colorScheme.primary
    val inactive = MaterialTheme.colorScheme.surfaceVariant
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(label, style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
        Surface(color = MaterialTheme.colorScheme.primaryContainer, shape = MaterialTheme.shapes.small) {
            Text("${value.toInt()}", Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
                color = MaterialTheme.colorScheme.onPrimaryContainer, style = MaterialTheme.typography.labelLarge)
        }
    }
    Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        Column(Modifier.widthIn(max = 248.dp).fillMaxWidth()) {
            Slider(
                value = value, onValueChange = onDrag, onValueChangeFinished = onCommit,
                valueRange = range.first.toFloat()..range.last.toFloat(),
                modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp).semantics { contentDescription = "Одновременные проверки: $label" },
                thumb = { Box(Modifier.size(14.dp).background(accent, CircleShape)) },
                track = { slider ->
                    Canvas(Modifier.fillMaxWidth().height(4.dp)) {
                        val fraction = ((slider.value - range.first) / (range.last - range.first)).coerceIn(0f, 1f)
                        val from = if (layoutDirection == LayoutDirection.Rtl) size.width else 0f
                        val end = if (layoutDirection == LayoutDirection.Rtl) 0f else size.width
                        val stroke = 3.dp.toPx()
                        drawLine(inactive, Offset(from, center.y), Offset(end, center.y), stroke, StrokeCap.Round)
                        drawLine(accent, Offset(from, center.y), Offset(from + (end - from) * fraction, center.y), stroke, StrokeCap.Round)
                    }
                }
            )
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Note(range.first.toString()); Note(range.last.toString())
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun TargetSettings(engine: UceEngine) {
    val io = rememberIo()
    var version by remember { mutableIntStateOf(0) }
    var results by remember { mutableStateOf(mapOf<String, Int>()) }
    var adding by rememberSaveable { mutableStateOf(false) }
    val all = remember(version) { engine.targets.all() }
    SettingsPage {
        item("target-intro") {
            SettingsCard("Тестовые адреса", "Самопроверка обращается к этим ресурсам напрямую, не через выбранный сервер.") {
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilledTonalButton(onClick = { adding = true }) {
                        Icon(Icons.Rounded.Add, null, Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp)); Text("Добавить адрес")
                    }
                    OutlinedButton(onClick = { io { results = engine.checkTargets().associate { it.first.id to it.second }; null } }) { Text("Самопроверка") }
                }
            }
        }
        items(all, key = { it.id }) { target ->
            val check = results[target.id]?.let { if (it == target.expectCode) "доступен" else if (it == 0) "нет ответа" else "код $it" }
            SettingsCard(target.category.title, check?.let { "Самопроверка: $it" }) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(target.url, maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
                        Note("Ожидаемый код: ${target.expectCode}")
                    }
                    if (!target.builtIn) IconButton(onClick = {
                        engine.config.customTargets = engine.config.customTargets.filter { it.id != target.id }
                        version++
                    }) { Icon(Icons.Rounded.DeleteOutline, "Удалить адрес") }
                    Switch(target.enabled, { on ->
                        engine.config.disabledTargets = if (on) engine.config.disabledTargets - target.id else engine.config.disabledTargets + target.id
                        version++
                    }, Modifier.semantics { contentDescription = target.category.title })
                }
            }
        }
    }
    if (adding) AddTargetDialog(onCancel = { adding = false }, onAdd = { url, category, code ->
        engine.config.customTargets = engine.config.customTargets + TestTarget("user-" + UUID.randomUUID(), category, url, code, builtIn = false)
        adding = false; version++
    })
}

@Composable
private fun AddTargetDialog(onCancel: () -> Unit, onAdd: (String, TargetCategory, Int) -> Unit) {
    var url by rememberSaveable { mutableStateOf("") }
    var category by rememberSaveable { mutableStateOf(TargetCategory.HTTPS.name) }
    var code by rememberSaveable { mutableStateOf("204") }
    val status = code.toIntOrNull()?.takeIf { it in 100..599 }
    AlertDialog(onDismissRequest = onCancel, title = { Text("Новый тестовый адрес") }, text = {
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Field(url, "URL ресурса", { url = it })
            Picker(TargetCategory.valueOf(category).title, TargetCategory.entries.toList(), { it.title }) { category = it.name }
            Field(code, "Ожидаемый HTTP-код", { code = it })
        }
    }, confirmButton = {
        TextButton(onClick = { if (status != null) onAdd(url.trim(), TargetCategory.valueOf(category), status) },
            enabled = status != null && SourceFetcher.validUrl(url.trim(), false)) { Text("Добавить") }
    }, dismissButton = { TextButton(onClick = onCancel) { Text("Отмена") } })
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun BuiltInSourcesCatalogDialog(engine: UceEngine, close: () -> Unit) {
    val io = rememberIo()
    var url by rememberSaveable { mutableStateOf(engine.config.registryUrl) }
    var key by rememberSaveable { mutableStateOf(engine.config.registryKey) }
    AlertDialog(
        onDismissRequest = close,
        title = { Text("Каталог встроенных источников") },
        text = {
            Column(
                Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Note("В приложении уже есть стандартные источники. Заполняйте эти поля только если хотите установить подписанный каталог от издателя. Ваши добавленные источники не изменятся.")
                Field(url, "HTTPS-адрес каталога", { url = it })
                Field(key, "Открытый ключ издателя (Base64)", { key = it })
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        enabled = url.trim().startsWith("https://") && key.isNotBlank(),
                        onClick = {
                            engine.config.registryUrl = url
                            engine.config.registryKey = key
                            io { engine.updateRegistry() }
                        }
                    ) { Text("Обновить каталог") }
                    OutlinedButton(onClick = {
                        io { if (engine.registry.rollback()) { engine.changed(); "Откат выполнен" } else "Предыдущей версии нет" }
                    }) { Text("Откатить") }
                }
            }
        },
        confirmButton = { TextButton(onClick = close) { Text("Закрыть") } }
    )
}

@Composable
private fun RouteSettings() {
    SettingsPage {
        item("route-intro") {
            SettingsCard("Маршруты инструментов", "У каждого инструмента свой маршрут. Изменение здесь не включает общий VPN.")
        }
        items(RoutedArea.entries.toList(), key = { it.name }) { area ->
            SettingsCard(area.title) { RouteBar(area, stacked = true) }
        }
    }
}
