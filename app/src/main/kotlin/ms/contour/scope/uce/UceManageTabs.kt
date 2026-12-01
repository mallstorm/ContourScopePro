package ms.contour.scope.uce

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.copyText
import java.util.UUID

@Composable
private fun Note(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

private fun day(at: Long) = if (at <= 0) "—" else java.text.DateFormat.getDateInstance(java.text.DateFormat.SHORT).format(at)
internal fun stamp(at: Long): String = if (at <= 0) "—" else java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT, java.text.DateFormat.SHORT).format(at)

@Composable
internal fun SourcesTab(engine: UceEngine) {
    val context = LocalContext.current
    val io = rememberIo()
    val sources by engine.query(emptyList<Source>()) { registry.all() }
    var edit by remember { mutableStateOf<Source?>(null) }
    var adding by remember { mutableStateOf(false) }
    var importing by remember { mutableStateOf(false) }
    fun change(block: () -> String?) = io { val message = block(); engine.changed(); message }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        ChipRow {
            AssistChip(onClick = { adding = true }, label = { Text("Добавить") })
            AssistChip(onClick = { engine.startScan(sources.filter { it.enabled }, verify = false) }, label = { Text("Проверить все") })
            AssistChip(onClick = { change { val broken = sources.filter { it.enabled && it.errors >= 3 }; broken.forEach { engine.registry.save(it.copy(enabled = false)) }; "Отключено: ${broken.size}" } }, label = { Text("Отключить нерабочие") })
            AssistChip(onClick = { importing = true }, label = { Text("Импорт") })
            AssistChip(onClick = { copyText(context, SourceListIo.export(sources), "Список источников скопирован") }, label = { Text("Экспорт") })
            AssistChip(onClick = { change { engine.registry.restoreDefaults(); "Стандартные источники восстановлены" } }, label = { Text("Восстановить") })
        }
        Note("Версия реестра: ${engine.registry.version}. Источник считается рабочим только по фактическим проверкам.")
        SoftCard(Modifier.weight(1f), padding = 8.dp) {
            LazyColumn(Modifier.fillMaxSize()) {
                items(sources, key = { it.id }) { s ->
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(s.name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Note("${s.state.title} · получено ${s.received} · новых ${s.unique} · рабочих ${s.working}/${s.checked} (${s.yield}%)" +
                                (if (s.httpStatus > 0) " · HTTP ${s.httpStatus} · ${s.averageLoadMs} мс" else "") + (if (s.lastError.isNotEmpty()) " · ${s.lastError}" else ""))
                            Note((s.defaultProtocol?.wire ?: "ссылки разных протоколов") + " · добавлен ${day(s.addedAt)} · загружен ${stamp(s.fetchedAt)} · раз в ${s.periodMinutes} мин" +
                                (if (s.errors > 0) " · повтор не раньше ${stamp(s.nextFetchAt())}" else ""))
                        }
                        Switch(s.enabled, { on -> change { engine.registry.save(s.copy(enabled = on, errors = if (on) 0 else s.errors)); null } })
                        TextButton(onClick = { edit = s }) { Text("…") }
                    }
                    HorizontalDivider()
                }
            }
        }
    }
    if (adding || edit != null) SourceDialog(engine, edit, { adding = false; edit = null })
    if (importing) {
        var text by remember { mutableStateOf("") }
        AlertDialog(onDismissRequest = { importing = false }, title = { Text("Импорт источников") },
            text = { OutlinedTextField(text, { text = it }, Modifier.fillMaxWidth().height(180.dp), placeholder = { Text("JSON из экспорта или по ссылке в строке") }) },
            confirmButton = { TextButton(onClick = { val value = text; importing = false; change { "Добавлено: ${SourceListIo.import(engine.registry, value)}" } }) { Text("Импорт") } })
    }
}

@Composable
private fun SourceDialog(engine: UceEngine, source: Source?, close: () -> Unit) {
    val io = rememberIo()
    var name by remember { mutableStateOf(source?.name.orEmpty()) }
    var url by remember { mutableStateOf(source?.url.orEmpty()) }
    var protocol by remember { mutableStateOf(source?.defaultProtocol) }
    var period by remember { mutableIntStateOf(source?.periodMinutes ?: 60) }
    val locked = source?.builtIn == true
    AlertDialog(onDismissRequest = close, title = { Text(if (source == null) "Новый источник" else "Источник") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(name, { name = it }, Modifier.fillMaxWidth(), label = { Text("Название") }, enabled = !locked, singleLine = true)
                OutlinedTextField(url, { url = it }, Modifier.fillMaxWidth(), label = { Text("Адрес списка") }, enabled = !locked, maxLines = 3)
                Picker("Период обновления: $period мин", listOf(15, 30, 60, 180, 360, 720, 1440), { "$it мин" }) { period = it }
                Picker("Строки ip:port: ${protocol?.title ?: "нет"}", listOf(null, Protocol.HTTP, Protocol.SOCKS4, Protocol.SOCKS5), { it?.title ?: "нет" }) { if (!locked) protocol = it }
                Note("Добавляйте только опубликованные для использования списки или собственные подписки.")
                if (source != null) ChipRow {
                    AssistChip(onClick = { engine.startScan(listOf(source), verify = false); close() }, label = { Text("Загрузить") })
                    AssistChip(onClick = { engine.startScan(listOf(source)); close() }, label = { Text("Загрузить и проверить") })
                    AssistChip(onClick = { io { engine.registry.delete(source); engine.changed(); null }; close() }, label = { Text(if (locked) "Отключить" else "Удалить") })
                }
            }
        },
        confirmButton = {
            TextButton(onClick = {
                io {
                    if (source == null) engine.registry.addUser(name, url.trim(), protocol, period)
                    else if (locked) engine.registry.save(source.copy(periodMinutes = period))
                    else {
                        require(SourceFetcher.validUrl(url, false)) { "Недопустимый адрес" }
                        engine.registry.save(source.copy(name = name, url = url.trim(), defaultProtocol = protocol, periodMinutes = period, errors = 0))
                    }
                    engine.changed(); "Сохранено"
                }
                close()
            }) { Text("Сохранить") }
        },
        dismissButton = { TextButton(onClick = close) { Text("Закрыть") } })
}

@Composable
internal fun UceSettingsTab(engine: UceEngine) {
    var section by remember { mutableIntStateOf(0) }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        ChipRow { listOf("Шлюз", "Проверка", "Серверы тестирования", "Реестр", "Маршруты").forEachIndexed { i, title -> Chip(title, section == i) { section = i } } }
        when (section) {
            0 -> GatewaySettings(engine)
            1 -> ScanSettings(engine)
            2 -> TargetSettings(engine, Modifier.weight(1f))
            3 -> RegistrySettings(engine)
            else -> SoftCard(Modifier.weight(1f), padding = 4.dp) {
                LazyColumn(Modifier.fillMaxSize()) {
                    items(RoutedArea.entries.toList()) { area ->
                        Text(area.title, Modifier.padding(start = 12.dp, top = 8.dp), style = MaterialTheme.typography.titleSmall)
                        RouteBar(area)
                        HorizontalDivider()
                    }
                }
            }
        }
    }
}

@Composable
private fun Field(value: String, label: String, onValue: (String) -> Unit, modifier: Modifier = Modifier.fillMaxWidth()) =
    OutlinedTextField(value, onValue, modifier, label = { Text(label) }, singleLine = true)

@Composable
private fun GatewaySettings(engine: UceEngine) {
    val io = rememberIo()
    val start = remember { engine.config.gateway }
    var http by remember { mutableStateOf(start.httpPort.toString()) }
    var socks by remember { mutableStateOf(start.socksPort.toString()) }
    var lan by remember { mutableStateOf(start.lan) }
    var user by remember { mutableStateOf(start.user) }
    var password by remember { mutableStateOf(start.password) }
    SoftCard {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) { Field(http, "Порт HTTP", { http = it }, Modifier.weight(1f)); Field(socks, "Порт SOCKS5", { socks = it }, Modifier.weight(1f)) }
        Row(verticalAlignment = Alignment.CenterVertically) { Column(Modifier.weight(1f)) { Text("Доступ из локальной сети"); Note("Выключено: шлюз виден только этому телефону") }; Switch(lan, { lan = it }) }
        Field(user, "Логин", { user = it })
        OutlinedTextField(password, { password = it }, Modifier.fillMaxWidth(), label = { Text("Пароль") }, singleLine = true,
            visualTransformation = androidx.compose.ui.text.input.PasswordVisualTransformation())
        Button(onClick = {
            io {
                val a = requireNotNull(http.toIntOrNull()?.takeIf { it in 1024..65535 }) { "Порт: 1024–65535" }
                val b = requireNotNull(socks.toIntOrNull()?.takeIf { it in 1024..65535 }) { "Порт: 1024–65535" }
                require(a != b) { "Порты должны различаться" }
                require(!lan || (user.length >= 3 && password.length >= 8)) { "Для сети нужны логин (от 3) и пароль (от 8 символов)" }
                engine.config.gateway = GatewayConfig(a, b, lan, user, password)
                "Сохранено. Применится при следующем подключении."
            }
        }) { Text("Сохранить") }
        Note("SOCKS5 поддерживает только TCP (без UDP ASSOCIATE).")
    }
}

@Composable
private fun ScanSettings(engine: UceEngine) {
    val context = LocalContext.current
    var timeout by remember { mutableIntStateOf(engine.config.timeoutMs) }
    var proxy by remember { mutableFloatStateOf(engine.config.customProxy.toFloat()) }
    var xray by remember { mutableFloatStateOf(engine.config.customXray.toFloat()) }
    var background by remember { mutableStateOf(engine.config.backgroundRecheck) }
    SoftCard {
        Text("Таймаут одного шага")
        ChipRow { listOf(4000, 6000, 10000, 15000).forEach { v -> Chip("${v / 1000} с", timeout == v) { timeout = v; engine.config.timeoutMs = v } } }
        Text("Пользовательский режим: прокси одновременно ${proxy.toInt()}")
        Slider(proxy, { proxy = it }, valueRange = 1f..96f, onValueChangeFinished = { engine.config.customProxy = proxy.toInt() })
        Text("Проверок Xray одновременно ${xray.toInt()}")
        Slider(xray, { xray = it }, valueRange = 1f..12f, onValueChangeFinished = { engine.config.customXray = xray.toInt() })
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) { Text("Фоновая перепроверка"); Note("Примерно раз в 30 минут, только Wi-Fi и не при низком заряде. Android может откладывать запуск.") }
            Switch(background, { background = it; engine.config.backgroundRecheck = it; UceRecheckWorker.schedule(context, it) })
        }
    }
}

@Composable
private fun TargetSettings(engine: UceEngine, modifier: Modifier) {
    val io = rememberIo()
    var version by remember { mutableIntStateOf(0) }
    var results by remember { mutableStateOf(mapOf<String, Int>()) }
    var url by remember { mutableStateOf("") }
    var category by remember { mutableStateOf(TargetCategory.HTTPS) }
    var code by remember { mutableStateOf("204") }
    val all = remember(version) { engine.targets.all() }
    SoftCard(modifier, padding = 8.dp) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Note("Ресурсы проверяются напрямую")
            Spacer(Modifier.weight(1f))
            TextButton(onClick = { io { results = engine.checkTargets().associate { it.first.id to it.second }; null } }) { Text("Самопроверка") }
        }
        LazyColumn(Modifier.weight(1f)) {
            items(all, key = { it.id }) { t ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(t.url, style = MaterialTheme.typography.bodySmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Note(t.category.title + (results[t.id]?.let { c -> if (c == t.expectCode) " · доступен" else if (c == 0) " · нет ответа" else " · код $c" } ?: ""))
                    }
                    if (!t.builtIn) TextButton(onClick = { engine.config.customTargets = engine.config.customTargets.filter { it.id != t.id }; version++ }) { Text("✕") }
                    Switch(t.enabled, { on -> engine.config.disabledTargets = if (on) engine.config.disabledTargets - t.id else engine.config.disabledTargets + t.id; version++ })
                }
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Picker(category.title, TargetCategory.entries.toList(), { it.title }) { category = it }
            Field(code, "Код", { code = it }, Modifier.width(90.dp))
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Field(url, "Свой ресурс (URL)", { url = it }, Modifier.weight(1f))
            TextButton(onClick = {
                if (SourceFetcher.validUrl(url, false)) {
                    engine.config.customTargets = engine.config.customTargets + TestTarget("user-" + UUID.randomUUID(), category, url.trim(), code.toIntOrNull() ?: 200, builtIn = false)
                    url = ""; version++
                }
            }) { Text("+") }
        }
    }
}

@Composable
private fun RegistrySettings(engine: UceEngine) {
    val io = rememberIo()
    var url by remember { mutableStateOf(engine.config.registryUrl) }
    var key by remember { mutableStateOf(engine.config.registryKey) }
    SoftCard {
        Note("Обновление списка источников без новой версии приложения. Файл принимается только по HTTPS, с подписью ECDSA P-256 (адрес + .sig) и номером версии выше установленной. Свои источники не затрагиваются. Официального сервера обновлений пока нет.")
        Field(url, "HTTPS-адрес реестра", { url = it })
        Field(key, "Открытый ключ издателя (Base64)", { key = it })
        ChipRow {
            AssistChip(onClick = { engine.config.registryUrl = url; engine.config.registryKey = key; io { engine.updateRegistry() } }, label = { Text("Обновить") })
            AssistChip(onClick = { io { if (engine.registry.rollback()) { engine.changed(); "Откат выполнен" } else "Предыдущей версии нет" } }, label = { Text("Откатить") })
        }
    }
}
