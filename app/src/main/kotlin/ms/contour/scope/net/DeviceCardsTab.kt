@file:OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)

package ms.contour.scope.net

import ms.contour.scope.design.ContourSheet
import ms.contour.scope.design.CompactTitle
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.ErrorCard
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.Metric
import ms.contour.scope.design.MetricStrip
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SmartSearchBar
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.TechDetails
import ms.contour.scope.design.TextDialog
import ms.contour.scope.design.shareText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import ms.contour.scope.design.whenText
import androidx.activity.compose.LocalActivity
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material.icons.automirrored.rounded.OpenInNew
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.DeviceRegistryStore
import ms.contour.scope.ProtocolRouter
import ms.contour.scope.ProtocolPreferences
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private fun cardTime(time: Long) = if (time > 0) SimpleDateFormat("d MMM yyyy, HH:mm", Locale.forLanguageTag("ru")).format(Date(time)) else "Неизвестно"

private fun categoryOf(type: String, text: String): String {
    val t = (type + " " + text).lowercase()
    return when {
        "роутер" in t || "router" in t || "шлюз" in t || "gateway" in t || "igd" in t -> "router"
        "камер" in t || "camera" in t || "onvif" in t || "rtsp" in t -> "camera"
        "nas" in t || "хранил" in t || "storage" in t -> "nas"
        "принтер" in t || "printer" in t || "ipp" in t -> "printer"
        "tv" in t || "телевиз" in t || "dlna" in t -> "tv"
        "пк" in t || "компьютер" in t || "windows" in t || "rdp" in t || "smb" in t -> "pc"
        else -> "other"
    }
}

private val CATEGORIES = listOf("router" to "Роутеры", "camera" to "Камеры", "nas" to "Хранилища", "printer" to "Принтеры", "tv" to "ТВ", "pc" to "Компьютеры", "other" to "Прочее")

private fun typeIcon(type: String, text: String): androidx.compose.ui.graphics.vector.ImageVector = when (categoryOf(type, text)) {
    "router" -> Icons.Rounded.Router; "camera" -> Icons.Rounded.Videocam; "nas" -> Icons.Rounded.Storage
    "printer" -> Icons.Rounded.Print; "tv" -> Icons.Rounded.Tv; "pc" -> Icons.Rounded.Computer; else -> Icons.Rounded.Devices
}

@Composable
internal fun DevicesTab(vm: NetViewModel, onTab: (Int) -> Unit = {},onRouter:(String)->Unit={}) {
    var archive by rememberSaveable { mutableStateOf(false) }
    var menu by remember { mutableStateOf(false) }
    LifecycleResumeEffect(vm) { vm.updateLan(); onPauseOrDispose { vm.leaveDiscovery() } }
    androidx.activity.compose.BackHandler(enabled = archive) { archive = false }
    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically) {
            if (archive) TextButton({ archive = false }) { Text("‹ Сейчас") }
            Text(if (archive) "История устройств" else "Локальная сеть", style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.weight(1f))
            if (!archive) Box {
                IconButton({ menu = true }) { Icon(Icons.Rounded.MoreVert, "Ещё") }
                DropdownMenu(menu, { menu = false }) {
                    DropdownMenuItem(text = { Text("История устройств") }, onClick = { menu = false; vm.leaveDiscovery(); archive = true })
                }
            }
        }
        if (archive) ArchivedDevicesTab(vm, onTab) else CurrentLanTab(vm,onRouter)
        if(!archive){
            val card=vm.selectedCard
            if(card!=null)DeviceCardSheet(vm,card) else vm.liveSelectedIp?.let{LiveDeviceSheet(vm,it)}
        }
    }
}

@Composable
private fun CurrentLanTab(vm: NetViewModel,onRouter:(String)->Unit) {
    val context = LocalContext.current
    var query by rememberSaveable { mutableStateOf("") }
    val lan = vm.lan
    val devices = if (lan != null) vm.liveAggregates() else emptyList()
    val gateway = lan?.gatewayIp
    val own = lan?.ownIp
    val responseIps = (devices.map { it.ip } + vm.presenceResult?.responses.orEmpty().keys).filter { it != own }.toSet()
    val other = devices.filter { it.ip != gateway && it.ip != own }
    val presence = vm.presenceResult?.responses.orEmpty().filterKeys { it != own && it != gateway && other.none { d -> d.ip == it } }
    val shown = other.filter {
        query.isBlank() || listOf(it.ip, it.primaryName, it.hostname, it.manufacturer, it.protocols.joinToString(" "))
            .any { value -> value.contains(query.trim(), ignoreCase = true) }
    }
    val shownPresence = presence.filter { query.isBlank() || it.key.contains(query.trim(), ignoreCase = true) || it.value.contains(query.trim(), ignoreCase = true) }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        MetricStrip(listOf(
            Metric(Icons.Rounded.Wifi, "Подключение", vm.connectionLabel),
            Metric(Icons.Rounded.Devices, "Наблюдаемые IP", responseIps.size.toString())
        ))
        if (lan == null) {
            EmptyState(Icons.Rounded.WifiOff, "Нет однозначной локальной сети",
                "Подключитесь к Wi-Fi или Ethernet. История доступна в меню «Ещё».")
            return@Column
        }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            if (vm.discovering) OutlinedButton(vm::stopDiscovery) { Text("Остановить") }
            else Button({ vm.startDiscovery(extendedPresence=lan.extendedSupported) }) { Icon(Icons.Rounded.Radar, null); Spacer(Modifier.width(6.dp)); Text("Обнаружить") }
            if (vm.discoveryTime > 0L) Text("Поиск: ${cardTime(vm.discoveryTime)}", style = MaterialTheme.typography.labelSmall)
        }
        if (!vm.discovering && lan.extendedSupported) OutlinedButton(onClick = { vm.startDiscovery(extendedPresence = false) },
            modifier = Modifier.fillMaxWidth()) { Text("Быстрый поиск (объявления сервисов)") }
        if (vm.discovering) LinearProgressIndicator(Modifier.fillMaxWidth())
        if (vm.discoveryStatus.isNotBlank()) Text(vm.discoveryStatus, style = MaterialTheme.typography.bodySmall)
        if (vm.discoveryError.isNotBlank()) ErrorCard(vm.discoveryError)
        LazyColumn(Modifier.weight(1f), contentPadding = PaddingValues(bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            item {
                val observation = vm.gatewayObservation?.takeIf { it.address == gateway }
                val service = devices.firstOrNull { it.ip == gateway }
                var details by rememberSaveable(gateway) { mutableStateOf(false) }
                SoftCard(padding = 12.dp) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(Icons.Rounded.Router, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(32.dp))
                        Spacer(Modifier.width(10.dp))
                        Column(Modifier.weight(1f)) {
                            Text(if (observation?.igd == true) "Маршрутизатор · объявлен UPnP IGD" else "Шлюз сети", style = MaterialTheme.typography.titleMedium)
                            Text(gateway ?: "Адрес не определён", style = MaterialTheme.typography.bodyLarge)
                            Text(listOfNotNull(observation?.description?.vendor?.takeIf { it.isNotBlank() }, observation?.description?.model?.takeIf { it.isNotBlank() })
                                 .joinToString(" · ").let { if (it.isEmpty()) "Производитель и модель не подтверждены" else "UPnP: $it" }, style = MaterialTheme.typography.bodySmall)
                            observation?.description?.name?.takeIf { it.isNotBlank() }?.let { Text("Имя UPnP: $it", style = MaterialTheme.typography.bodySmall) }
                        }
                    }
                    val web = observation?.web
                    if (web != null && observation != null) {
                        Text(if (observation.announced) "Объявленный интерфейс · HTTP ${observation.webCode}" else "Ответ веб-сервиса · HTTP ${observation.webCode}; панель управления не подтверждена",
                            style = MaterialTheme.typography.labelSmall, modifier = Modifier.padding(top = 8.dp))
                        Text(web.toString(), style = MaterialTheme.typography.bodySmall)
                        if (web.scheme == "http") Text("HTTP: соединение без шифрования", style = MaterialTheme.typography.labelSmall)
                        Button(onClick = { if (!vm.openGateway(context)) toast(context, "Нет актуального подтверждённого адреса. Повторите поиск.") },
                            enabled = !vm.discovering, modifier = Modifier.fillMaxWidth().padding(top = 6.dp)) {
                            Icon(Icons.AutoMirrored.Rounded.OpenInNew, null); Spacer(Modifier.width(6.dp)); Text("Открыть")
                        }
                        Text("Откроется в браузере по системному маршруту.", style = MaterialTheme.typography.labelSmall)
                    } else Text(if (vm.discoveryTime > 0) "Веб-интерфейс не подтверждён." else "Нажмите «Обнаружить» для проверки веб-интерфейса.",
                        style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 6.dp))
                    if(gateway?.contains(':')==true)Text("IPv6 · действия недоступны",style=MaterialTheme.typography.labelSmall)
                    if(gateway!=null&&!gateway.contains(':')&&vm.discoveryTime>0&&!vm.discovering) OutlinedButton({if(!vm.openLiveDevice(gateway))toast(context,"Адрес или сеть недоступны")},modifier=Modifier.fillMaxWidth()){Text("Устройство и сервисы")}
                    if(gateway!=null&&lan?.manageableGateway==gateway){
                        OutlinedButton({val exact=vm.currentGatewayForRouter(gateway);if(exact==null)toast(context,"Сеть изменилась: повторите поиск")else onRouter(exact)},modifier=Modifier.fillMaxWidth()){Text("Список клиентов через API роутера")}
                        Text("RouterOS 7 / OpenWrt · с разрешением владельца и учётными данными. Для других роутеров полный список не гарантируется.",style=MaterialTheme.typography.labelSmall)
                    }
                    if (service != null) {
                        TextButton({ details = !details }) { Text(if (details) "Скрыть подробности" else "Подробности · ${service.services.size} ответов") }
                        if (details) service.services.forEach { item ->
                            Text(listOf(item.protocol, item.name, item.services).filter { !it.isNullOrBlank() }.distinct().joinToString(" · "),
                                style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
            }
            item {
                SoftCard(padding = 10.dp) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(Icons.Rounded.Smartphone, null, tint = MaterialTheme.colorScheme.primary)
                        Spacer(Modifier.width(10.dp))
                        Column { Text("Это устройство", style = MaterialTheme.typography.titleSmall); Text(lan.ownIp, style = MaterialTheme.typography.bodyMedium)
                            Text("Адрес из настроек Android, не результат проверки", style = MaterialTheme.typography.labelSmall) }
                    }
                }
            }
            item {
                Text("Устройства в этой локальной сети", style = MaterialTheme.typography.titleMedium)
                Text("Ответы и объявления сервисов в этой сети, а не полный список клиентов роутера. Устройства могут не отвечать.", style = MaterialTheme.typography.bodySmall)
                if (!vm.discovering && vm.presenceResult == null) Text(if (lan.extendedSupported) "«Обнаружить»: ICMP и до 5 TCP-проверок на адрес; ${lan.extendedScopeDescription}, максимум 254 адреса." else "Расширенный поиск доступен в частной IPv4 сети /16–/30.", style = MaterialTheme.typography.labelSmall)
                vm.presenceResult?.let {
                    Text("Адресов проверено: ${it.attempted} из ${it.planned} · ответов: ${it.responses.size} · без подтверждения: ${it.planned - it.responses.size}", style = MaterialTheme.typography.labelSmall)
                    if (it.planned > 0 && it.attempted == 0) Text("Локальные сокеты недоступны. Проверьте разрешения сети и VPN.", style = MaterialTheme.typography.labelSmall)
                }
                if (other.isNotEmpty() || presence.isNotEmpty()) OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), label = { Text("Фильтр устройств") }, singleLine = true)
            }
            if (!vm.discovering && shown.isEmpty() && shownPresence.isEmpty()) item {
                Text(when {
                    query.isNotBlank() -> "Совпадений нет"
                    vm.discoveryTime > 0L -> "Другие устройства не подтвердили присутствие."
                    else -> "Запустите обнаружение или расширенный поиск."
                })
            }
            items(shown, key = { "reply:" + it.ip }) { device ->
                var expanded by rememberSaveable { mutableStateOf(false) }
                SoftCard(padding = 12.dp, onClick = { if(!vm.openLiveDevice(device.ip))toast(context,if(device.ip.contains(':'))"Действия для IPv6 пока недоступны" else "Текущий адрес недоступен для проверки") }) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(Icons.Rounded.Devices, null, tint = MaterialTheme.colorScheme.primary)
                        Spacer(Modifier.width(10.dp))
                        Column(Modifier.weight(1f)) {
                            Text(device.primaryName.ifEmpty { device.hostname.ifEmpty { device.ip } }, style = MaterialTheme.typography.titleSmall)
                            Text(listOf(device.ip, device.manufacturer, device.model, device.protocols.joinToString(", "))
                                .filter(String::isNotBlank).distinct().joinToString(" · "), style = MaterialTheme.typography.bodySmall)
                            if(device.ip.contains(':'))Text("IPv6 · действия недоступны",style=MaterialTheme.typography.labelSmall)
                        }
                        Icon(if (expanded) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore, "Подробности")
                    }
                    TextButton({expanded=!expanded}){Text(if(expanded)"Скрыть подробности" else "Подробности")}
                    if (expanded) device.services.forEach { service ->
                        Text(listOf(service.protocol, service.name, service.services).filter { !it.isNullOrBlank() }
                            .distinct().joinToString(" · "), style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 4.dp))
                    }
                }
            }
            items(shownPresence.entries.toList(), key = { "tcp:" + it.key }) { response ->
                SoftCard(padding = 10.dp,onClick={if(!vm.openLiveDevice(response.key))toast(context,"Адрес или сеть недоступны")}) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(Icons.Rounded.Devices, null, tint = MaterialTheme.colorScheme.primary)
                        Spacer(Modifier.width(10.dp))
                        Column { Text(response.key, style = MaterialTheme.typography.titleSmall); Text(response.value, style = MaterialTheme.typography.bodySmall)
                            Text("Тип устройства не определён", style = MaterialTheme.typography.labelSmall) }
                    }
                }
            }
        }
    }
}

@Composable
private fun LiveDeviceSheet(vm:NetViewModel,ip:String){
    val context=LocalContext.current;val activity=LocalActivity.current
    val preferredHandlers=remember(ip){mutableStateMapOf<String,String>()}
    val services=vm.selectedLiveServices()
    var ports by remember(ip){mutableStateOf(LiveServicePolicy.commonPorts.toSet())}
    var expanded by remember(ip){mutableStateOf(false)}
    ContourSheet(onDismissRequest=vm::closeLiveDevice){
        LazyColumn(Modifier.fillMaxWidth().weight(1f,fill=false),contentPadding=PaddingValues(horizontal=16.dp,vertical=8.dp),
            verticalArrangement=Arrangement.spacedBy(8.dp)){
            item{
                Text("Устройство · $ip",style=MaterialTheme.typography.titleLarge)
                Text("Текущая локальная сеть",style=MaterialTheme.typography.labelSmall)
                TextButton({shareText(context,ip+"\n"+services.joinToString("\n"){"${it.protocol}:${it.port} · ${it.evidence}"},"Текущее устройство")}){Text("Поделиться")}
                vm.liveDeviceDescription?.description?.let{desc->Text(listOf(desc.vendor,desc.model,desc.name).filter{it.isNotBlank()}.joinToString(" · ").ifEmpty{"Модель не объявлена"},style=MaterialTheme.typography.bodySmall)}
                if(vm.canCheckLiveDescription())OutlinedButton(vm::checkLiveDescription,enabled=!vm.livePortRunning,modifier=Modifier.fillMaxWidth()){Text("Проверить описание и веб-интерфейс")}
                SectionTitle("Порты одного устройства")
                Text("TCP и поддерживаемые сигнатуры, не проверка пароля. Другие адреса не сканируются.",style=MaterialTheme.typography.bodySmall)
                TextButton({expanded=!expanded}){Text(if(expanded)"Скрыть выбор" else "Выбрано портов: ${ports.size} (RDP 3389/3390)")}
                if(expanded)FlowRow(horizontalArrangement=Arrangement.spacedBy(4.dp)){
                    LiveServicePolicy.commonPorts.forEach{port->FilterChip(selected=port in ports,enabled=!vm.livePortRunning,
                        onClick={ports=if(port in ports)ports-port else ports+port},label={Text(port.toString())})}
                }
                if(vm.livePortRunning)OutlinedButton(vm::stopLivePortCheck,modifier=Modifier.fillMaxWidth()){Text("Остановить")}
                else Button({vm.checkLivePorts(ports)},enabled=ports.isNotEmpty(),modifier=Modifier.fillMaxWidth()){Text("Проверить выбранные порты")}
                if(vm.livePortRunning)LinearProgressIndicator(Modifier.fillMaxWidth())
                if(vm.livePortStatus.isNotBlank())Text(vm.livePortStatus,style=MaterialTheme.typography.bodySmall)
            }
            item{SectionTitle("Сервисы этого адреса")}
            if(services.isEmpty())item{Text("Подтверждённых или объявленных сервисов пока нет. Можно проверить порты.")}
            items(services,key={it.id}){service->
                SoftCard(padding=10.dp){
                    Text("${service.protocol} · ${service.port}",style=MaterialTheme.typography.titleSmall)
                    Text(when(service.evidence){
                        LiveEvidence.ANNOUNCED->"Объявлен устройством; соединение не проверено"
                        LiveEvidence.CONFIRMED->"Получен ответ протокола; вход не проверен"
                        LiveEvidence.TCP_ONLY->"TCP-порт открыт; протокол неизвестен"
                    },style=MaterialTheme.typography.labelSmall)
                    if(service.uri!=null){
                        Text(service.uri,style=MaterialTheme.typography.bodySmall)
                        val builtin=service.protocol in setOf("HTTP","HTTPS","ONVIF","RDP","VNC","TELNET","MQTT","SSH","SFTP","FTP","FTPS","WEBDAV","SNMP","DLNA")
                        val external=service.protocol !in setOf("ONVIF","DLNA")
                        val handler=preferredHandlers[service.protocol]?:ProtocolPreferences.handler(context,service.protocol)
                        Text("Предпочтительный способ открытия",style=MaterialTheme.typography.labelSmall)
                        FlowRow(horizontalArrangement=Arrangement.spacedBy(4.dp)){
                            listOf(ProtocolPreferences.ASK to "Выбрать",ProtocolPreferences.BUILTIN to "В «Контуре»",ProtocolPreferences.EXTERNAL to "Внешний").forEach{(id,label)->
                                val enabled=id==ProtocolPreferences.ASK||id==ProtocolPreferences.BUILTIN&&builtin||id==ProtocolPreferences.EXTERNAL&&external
                                FilterChip(selected=handler==id||(id==ProtocolPreferences.ASK&&handler==ProtocolPreferences.PANEL),enabled=enabled,
                                    onClick={preferredHandlers[service.protocol]=id;ProtocolPreferences.setHandler(context,service.protocol,id)},label={Text(label)})
                            }
                        }
                        if(builtin){
                            val title=when(service.protocol){"ONVIF"->"Камера · сведения и профили";"RDP"->"RDP · параметры подключения";"VNC"->"VNC · удалённый экран";"TELNET"->"Telnet · консоль";"MQTT"->"MQTT · брокер";"SSH"->"SSH · терминал";"SFTP"->"SFTP · файлы";"FTP"->"FTP · файлы";"FTPS"->"FTPS · файлы";"WEBDAV"->"WebDAV · файлы";"SNMP"->"SNMP · сведения";"DLNA"->"DLNA · медиатека";else->"Во встроенном браузере"}
                            val action:()->Unit={if(activity==null||!vm.openLiveService(activity,service,true))toast(context,"Наблюдение устарело")}
                            if(handler==ProtocolPreferences.BUILTIN)Button(action,modifier=Modifier.fillMaxWidth()){Text(title)}
                            else OutlinedButton(action,modifier=Modifier.fillMaxWidth()){Text(title)}
                        }
                        if(external){
                            val title=when(service.protocol){"RDP"->"Открыть в RDP / Windows App";"HTTP","HTTPS"->"Открыть веб-страницу";else->"Открыть в другом приложении"}
                            val action:()->Unit={if(activity==null||!vm.openLiveService(activity,service))toast(context,"Не удалось открыть текущий адрес")}
                            if(handler==ProtocolPreferences.EXTERNAL)Button(action,modifier=Modifier.fillMaxWidth()){Text(title)}
                            else OutlinedButton(action,modifier=Modifier.fillMaxWidth()){Text(title)}
                        }
                        if(!builtin)Text("Прямой встроенный клиент с точной локальной привязкой пока недоступен. Сохраните адрес в «Подключениях» для отдельного ручного подключения.",style=MaterialTheme.typography.labelSmall)
                        if(service.protocol in setOf("VNC","TELNET","MQTT","ONVIF","SSH","SFTP","FTP","FTPS","WEBDAV","SNMP","DLNA"))Text("Встроенный клиент использует выбранную локальную сеть; подключение только отдельной командой.",style=MaterialTheme.typography.labelSmall)
                        if(external||service.protocol in setOf("RDP","HTTP","HTTPS"))Text("Браузер и внешний клиент используют системный маршрут Android.",style=MaterialTheme.typography.labelSmall)
                        if(service.protocol!="DLNA")Row{
                            TextButton({if(!vm.copyLiveService(context,service))toast(context,"Наблюдение устарело")}){Text("Копировать")}
                            TextButton({toast(context,if(vm.saveLiveService(service))"Сохранено в подключения" else "Наблюдение устарело или не сохранено")}){Text("Сохранить")}
                        }
                    }else if(service.protocol=="RTSP"&&service.evidence!=LiveEvidence.TCP_ONLY){
                        var streamPath by remember(service.id){mutableStateOf("")}
                        Text("Сервер RTSP; укажите точный путь потока. Подключение только по нажатию; используется системная сеть Android.",style=MaterialTheme.typography.bodySmall)
                        OutlinedTextField(streamPath,{streamPath=it.take(512)},label={Text("Путь потока (/...)")},singleLine=true,modifier=Modifier.fillMaxWidth())
                        val valid=LiveServicePolicy.rtspPath(service.host,service.port,streamPath)!=null
                        OutlinedButton({if(activity==null||!vm.openLiveRtsp(activity,service,streamPath,true))toast(context,"Адрес или наблюдение недействительны")},enabled=valid,modifier=Modifier.fillMaxWidth()){Text("Открыть в «Контуре»")}
                        OutlinedButton({if(activity==null||!vm.openLiveRtsp(activity,service,streamPath,false))toast(context,"Не удалось открыть текущий адрес")},enabled=valid,modifier=Modifier.fillMaxWidth()){Text("Открыть в другом проигрывателе")}
                    }else Text("Нет подтверждённого адреса для открытия.",style=MaterialTheme.typography.bodySmall)
                }
            }
            item{SectionTitle("Имя, сведения и история")}
            if(vm.liveHistoryCards.isEmpty())item{
                Text("Связанная текущая запись не сохранена. Старые совпадения по IP не используются.",style=MaterialTheme.typography.bodySmall)
                OutlinedButton(vm::saveLiveHistory){Text("Сохранить текущее устройство")}
            }
            items(vm.liveHistoryCards,key={it.id}){card->
                SoftCard(padding=10.dp,onClick={vm.showCard(card.id)}){
                    Text(card.title,style=MaterialTheme.typography.titleMedium)
                    Text("Имя, история, объединение, разделение и сохранённые сведения",style=MaterialTheme.typography.labelSmall)
                }
            }
        }
    }
}

@Composable
private fun ArchivedDevicesTab(vm: NetViewModel, onTab: (Int) -> Unit) {
    var wol by remember { mutableStateOf(false) }
    var history by remember { mutableStateOf(false) }
    val context = LocalContext.current
    val t = tones
    var clearArchive by remember { mutableStateOf(false) }
    LaunchedEffect(vm) { vm.refreshCards() }
    var lastScan by remember { mutableStateOf<ms.contour.scope.Models.ScanSession?>(null) }
    LaunchedEffect(vm.scan.active) {
        lastScan = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { try { ms.contour.scope.DataStore(context.applicationContext).scans().firstOrNull() } catch (e: Exception) { null } }
    }
    var showFilters by remember { mutableStateOf(false) }
    var typeFilter by remember { mutableStateOf("") }
    fun typeOf(card: DeviceRegistryStore.Card): String {
        val o = card.observations.firstOrNull()
        val ident = try { o?.identity() } catch (e: Exception) { null }
        return categoryOf(ident?.deviceType.orEmpty().ifEmpty { try { o?.data?.optString("deviceType").orEmpty() } catch (e: Exception) { "" } }, card.title + " " + card.protocols)
    }
    val filtered = vm.cards.filter { typeFilter.isEmpty() || typeOf(it) == typeFilter }
    val present = vm.cards.map { typeOf(it) }.toSet()
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp).padding(top = 8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        SmartSearchBar(vm.cardQuery, vm::searchCards, "Найти устройство, IP, MAC или сервис", onGo = { vm.refreshCards() }, scan = true)
        if (vm.cardsLoading) LinearProgressIndicator(Modifier.fillMaxWidth())
        if (vm.cardsError.isNotBlank()) ErrorCard(vm.cardsError)
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            item {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text("Архив карточек (${vm.cardCount})", style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                    TextButton(onClick = { showFilters = !showFilters }, contentPadding = PaddingValues(horizontal = 6.dp)) {
                        Icon(Icons.Rounded.FilterList, null, Modifier.size(18.dp)); Spacer(Modifier.width(2.dp)); Text(if (typeFilter.isNotEmpty()) "Фильтры •" else "Фильтры", maxLines = 1)
                    }
                    var menu by remember { mutableStateOf(false) }
                    Box {
                        IconButton(onClick = { menu = true }, modifier = Modifier.size(34.dp)) { Icon(Icons.Rounded.MoreVert, "Ещё", tint = MaterialTheme.colorScheme.primary) }
                        DropdownMenu(menu, { menu = false }) {
                            DropdownMenuItem(text = { Text("Поделиться списком") }, leadingIcon = { Icon(Icons.Rounded.Share, null) }, onClick = {
                                menu = false
                                val text = vm.cards.joinToString("\n") { c -> c.title + " — " + c.addresses + " — " + c.protocols }
                                shareText(context, text.ifEmpty { "Устройств нет" }, "Устройства сети")
                            })
                            DropdownMenuItem(text = { Text("Обновить архив") }, leadingIcon = { Icon(Icons.Rounded.Refresh, null) },
                                onClick = { menu = false; vm.refreshCards() })
                            DropdownMenuItem(text = { Text("Очистить архив устройств") }, leadingIcon = { Icon(Icons.Rounded.DeleteOutline, null) },
                                enabled = !vm.discovering && !vm.scan.active, onClick = { menu = false; clearArchive = true })
                            DropdownMenuItem(text = { Text("История изменений") }, leadingIcon = { Icon(Icons.Rounded.History, null) }, onClick = { menu = false; history = true })
                            DropdownMenuItem(text = { Text("Включить по сети (WoL)") }, leadingIcon = { Icon(Icons.Rounded.PowerSettingsNew, null) }, onClick = { menu = false; wol = true })
                        }
                    }
                    Spacer(Modifier.width(4.dp))
                }
            }
            if (showFilters) item {
                Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    MiniChip("Все", typeFilter.isEmpty()) { typeFilter = "" }
                    CATEGORIES.filter { it.first in present }.forEach { (id, title) -> MiniChip(title, typeFilter == id) { typeFilter = if (typeFilter == id) "" else id } }
                }
            }
            if (filtered.isEmpty() && vm.cards.isNotEmpty()) item { Text("Под выбранные фильтры ничего не подходит.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant) }
            if (vm.cards.isEmpty() && !vm.cardsLoading) item {
                EmptyState(Icons.Rounded.Devices, if (vm.cardCount == 0) "Пока пусто" else "Ничего не найдено",
                    "Здесь сохраняются результаты прошлых проверок и карточки ваших подключений.")
            }
            items(filtered, key = { it.id }) { card ->
                val obs = card.observations.firstOrNull()
                val identity = try { obs?.identity() } catch (e: Exception) { null }
                val vendor = identity?.manufacturer.orEmpty()
                val type = identity?.deviceType.orEmpty().ifEmpty { try { obs?.data?.optString("deviceType").orEmpty() } catch (e: Exception) { "" } }
                val protocols = card.protocols.split(',').map { it.trim() }.filter { it.isNotEmpty() }
                val confidence = identity?.confidenceLabel() ?: "—"
                Row(
                    Modifier.fillMaxWidth().shadow(1.dp, RoundedCornerShape(14.dp)).clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainerLowest)
                        .clickable { vm.showCard(card.id) }.padding(horizontal = 8.dp, vertical = 7.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    IconBadge(typeIcon(type, card.title + " " + card.protocols), MaterialTheme.colorScheme.onPrimary, MaterialTheme.colorScheme.primary, 40.dp)
                    Spacer(Modifier.width(8.dp))
                    Column(Modifier.weight(1.4f)) {
                        Text(card.title, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(card.addresses.substringBefore(',').trim(), style = MaterialTheme.typography.labelLarge, fontFamily = FontFamily.Monospace, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(type.ifEmpty { "Сетевое устройство" }, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                    Column(Modifier.weight(1f).padding(horizontal = 4.dp)) {
                        if (vendor.isNotEmpty()) Pill(vendor, t.info, t.infoSoft)
                        Text(protocols.take(3).joinToString(", ").ifEmpty { "—" }, style = MaterialTheme.typography.labelSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    }
                    Column(Modifier.weight(1f), horizontalAlignment = Alignment.Start) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Icon(Icons.Rounded.VerifiedUser, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(16.dp)); Spacer(Modifier.width(3.dp))
                            Text(confidence, style = MaterialTheme.typography.labelSmall, maxLines = 2)
                        }
                        Spacer(Modifier.height(3.dp))
                        Text(cardTime(card.updatedAt), style = MaterialTheme.typography.labelSmall, maxLines = 2)
                    }
                    Icon(Icons.Rounded.ChevronRight, null, tint = MaterialTheme.colorScheme.outline)
                }
            }
            if (vm.cards.size >= vm.cardLimit) item { TextButton(onClick = vm::moreCards) { Text("Показать ещё") } }
            item {
                CompactTitle("Последняя проверка", action = "История ›") { history = true }
                val s = lastScan
                SoftCard(padding = 10.dp) {
                    if (s == null) Text("Сканирование портов ещё не запускалось. Откройте вкладку «Сканер».", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    else {
                        val done = if (s.totalProbes > 0) (s.completedProbes * 100 / s.totalProbes).coerceIn(0, 100) else 100
                        val risky = s.openResults.count { it.port in setOf(21, 23, 135, 139, 445, 3389, 5900) }
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            IconBadge(Icons.Rounded.MyLocation, MaterialTheme.colorScheme.onPrimary, MaterialTheme.colorScheme.primary, 40.dp)
                            Spacer(Modifier.width(10.dp))
                            Column(Modifier.weight(1f)) {
                                Text("Сканирование сети", style = MaterialTheme.typography.titleMedium)
                                Text(s.targetExpression + " • " + (if (s.cancelled) "прервано" else "Полная проверка"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            }
                            Column(horizontalAlignment = Alignment.End) {
                                if (s.cancelled) Pill("Остановлено", t.warn, t.warnSoft) else Pill("Завершено", t.good, t.goodSoft, icon = Icons.Rounded.Check)
                                Text(whenText(s.timestamp), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                        }
                        Row(Modifier.fillMaxWidth().padding(top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                            LinearProgressIndicator(progress = { done / 100f }, modifier = Modifier.weight(1f).height(6.dp).clip(RoundedCornerShape(3.dp)))
                            Spacer(Modifier.width(8.dp)); Text("$done%", style = MaterialTheme.typography.labelLarge)
                        }
                        Row(Modifier.fillMaxWidth().padding(top = 8.dp)) {
                            ScanStat(Icons.Rounded.Devices, "Адресов с ответом", s.openResults.map { it.ip }.distinct().size.toString(), Modifier.weight(1f))
                            ScanStat(Icons.Rounded.Layers, "Проверено портов", "%,d".format(Locale("ru"), s.completedProbes), Modifier.weight(1f))
                            ScanStat(Icons.Rounded.LockOpen, "Открытых сервисов", s.openResults.size.toString(), Modifier.weight(1f))
                            ScanStat(Icons.Rounded.WarningAmber, "Рискованных портов", risky.toString(), Modifier.weight(1f), if (risky == 0) t.good else t.bad)
                        }
                    }
                }
            }
            item {
                CompactTitle("Быстрые действия")
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NetQuick(Icons.Rounded.Checklist, "Сканер портов", "Проверка портов и сервисов", Modifier.weight(1f)) { onTab(1) }
                    NetQuick(Icons.Rounded.AddCircleOutline, "Добавить подключение", "VPN, SSH, RDP и др.", Modifier.weight(1f)) { onTab(2) }
                }
            }
            item {
                Text("Без устойчивого ID карточка относится к адресу и сервису. Одинаковые названия не доказывают, что это одно устройство.", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
    vm.selectedCard?.let { DeviceCardSheet(vm, it) }
    if (wol) WolSheet(vm) { wol = false }
    if (history) DeviceHistorySheet("") { history = false }
    if (clearArchive) AlertDialog(
        onDismissRequest = { clearArchive = false },
        title = { Text("Очистить архив устройств?") },
        text = { Text("Удалятся снимки локальной сети и карточки из прошлых обнаружений и проверок портов вместе с их историей. Сохранённые подключения и отчёты о портах останутся.") },
        confirmButton = { TextButton({ clearArchive = false; vm.clearDeviceArchive() }) { Text("Очистить") } },
        dismissButton = { TextButton({ clearArchive = false }) { Text("Отмена") } }
    )
}

@Composable
private fun ScanStat(icon: androidx.compose.ui.graphics.vector.ImageVector, label: String, value: String, modifier: Modifier, color: androidx.compose.ui.graphics.Color? = null) {
    Column(modifier, horizontalAlignment = Alignment.CenterHorizontally) {
        Icon(icon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
        Text(label, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = androidx.compose.ui.text.style.TextAlign.Center, maxLines = 2, minLines = 2)
        Text(value, style = MaterialTheme.typography.titleMedium, color = color ?: MaterialTheme.colorScheme.onSurface)
    }
}

@Composable
private fun NetQuick(icon: androidx.compose.ui.graphics.vector.ImageVector, title: String, sub: String, modifier: Modifier, onClick: () -> Unit) {
    SoftCard(modifier, onClick = onClick, padding = 8.dp) {
        Row(verticalAlignment = Alignment.Top) {
            Icon(icon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(22.dp))
            Spacer(Modifier.width(4.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleSmall, maxLines = 2)
                Text(sub, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 3)
            }
        }
    }
}

@Composable
private fun DeviceCardSheet(vm: NetViewModel, card: DeviceRegistryStore.Card) {
    val activity = LocalActivity.current
    val context = LocalContext.current
    var history by remember(card.id) { mutableStateOf(false) }
    var rename by remember(card.id) { mutableStateOf(false) }
    var merging by remember(card.id) { mutableStateOf(false) }
    var splitting by remember(card.id) { mutableStateOf(false) }
    var splitName by remember(card.id) { mutableStateOf(false) }
    val selected = remember(card.id) { mutableStateListOf<String>() }
    ContourSheet(onDismissRequest = vm::closeCard) {
        LazyColumn(Modifier.fillMaxWidth().weight(1f, fill = false), contentPadding = PaddingValues(start = 20.dp, end = 20.dp, bottom = 28.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            item {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(card.title, Modifier.weight(1f), style = MaterialTheme.typography.titleLarge)
                    IconButton(onClick = { rename = true }) { Icon(Icons.Rounded.Edit, "Переименовать") }
                }
                Text(card.addresses, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodyMedium)
                Text("ID карточки: ${card.id}", style = MaterialTheme.typography.labelSmall)
                Text("Создана: ${cardTime(card.createdAt)}\nОбновлена: ${cardTime(card.updatedAt)}", style = MaterialTheme.typography.bodySmall)
                if (card.priorNames.isNotEmpty()) Text("Сохранённые имена: ${card.priorNames.joinToString()}", style = MaterialTheme.typography.bodySmall)
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = { history = true }) { Text("История") }
                    OutlinedButton(onClick = { merging = true }) { Text("Объединить") }
                    OutlinedButton(onClick = { splitting = !splitting; selected.clear() }, enabled = card.memberCount > 1) { Text(if (splitting) "Отмена" else "Разделить") }
                }
                if (splitting) {
                    Text("Выберите записи, которые нужно перенести в отдельную карточку. Остальные останутся здесь.", style = MaterialTheme.typography.bodySmall)
                    Button(onClick = { splitName = true }, enabled = selected.isNotEmpty() && selected.size < card.memberCount) { Text("Отделить выбранные (${selected.size})") }
                }
                if(vm.liveSelectedIp!=null)Text("Сохранённые наблюдения; сервисы текущей сети открываются из активной карточки.",style=MaterialTheme.typography.labelSmall)
                SectionTitle("Источники и сервисы (${card.memberCount})")
            }
            item { CardLeaseLinks(card.id, card.memberCount) }
            if (vm.cardsError.isNotBlank()) item { ErrorCard(vm.cardsError) }
            items(card.observations, key = { it.id }) { o ->
                SoftCard(padding = 12.dp) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        if (splitting) Checkbox(o.id in selected, { checked -> if (checked) selected.add(o.id) else selected.remove(o.id) })
                        Column(Modifier.weight(1f)) {
                            Text("${o.protocol} · ${o.host}${if (o.port > 0) ":${o.port}" else ""}", style = MaterialTheme.typography.titleSmall)
                            Text("${o.sourceLabel()} · ${cardTime(o.seenAt)}", style = MaterialTheme.typography.labelSmall)
                        }
                        if (!splitting && vm.liveSelectedIp==null) IconButton(onClick = {
                            try {
                                val endpoint = o.endpoint(context)
                                if (endpoint != null && activity != null) ProtocolRouter.openActionPanel(activity, endpoint)
                                else toast(context, "Подключение уже удалено")
                            } catch (e: Exception) { toast(context, "Не удалось открыть сервис") }
                        }) { Icon(Icons.AutoMirrored.Rounded.OpenInNew, "Открыть сервис") }
                    }
                    if (o.protocol == "ONVIF" && vm.liveSelectedIp==null) TextButton(onClick = {
                        try { val endpoint = o.endpoint(context); if (endpoint != null && activity != null) ProtocolRouter.openBuiltIn(activity, endpoint) }
                        catch (e: Exception) { toast(context, "Не удалось открыть центр камеры") }
                    }) { Text("Камера: профили и видео") }
                    Text(o.scope.label, style = MaterialTheme.typography.bodySmall)
                    if (o.stableId.isNotBlank()) Text("Объявленный ID: ${o.stableId}", style = MaterialTheme.typography.labelSmall)
                    if (o.ambiguous) Text("Совпадение ID неоднозначно — требуется ручная проверка", color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                    if (o.manual) Text("Расположение задано вручную", style = MaterialTheme.typography.labelSmall)
                    val details = listOf("location", "services", "evidence", "banner").map { o.data.optString(it) }.filter { it.isNotBlank() }.joinToString("\n")
                    if (details.isNotBlank()) TechDetails(details)
                    if (o.identity().findings.isNotEmpty()) DeviceIdentityDetails(o.identity(), o.data.optString("tlsTrust", "not_applicable"))
                }
            }
            if (card.observations.size < card.memberCount) item { TextButton(onClick = vm::moreObservations) { Text("Ещё записи") } }
        }
    }
    if (history) DeviceHistorySheet(card.id) { history = false }
    if (rename) TextDialog("Название устройства", card.alias, "Например: камера у входа", onClose = { rename = false }) { vm.renameCard(card.id, it); rename = false }
    if (splitName) TextDialog("Новая карточка", "", "Название (необязательно)", onClose = { splitName = false }) { vm.splitCard(card.id, selected.toList(), it); selected.clear(); splitting = false; splitName = false }
    if (merging) MergeCardsDialog(vm, card) { merging = false }
}

@Composable
private fun MergeCardsDialog(vm: NetViewModel, card: DeviceRegistryStore.Card, close: () -> Unit) {
    val context = LocalContext.current
    var query by remember { mutableStateOf("") }
    var limit by remember { mutableIntStateOf(100) }
    var options by remember { mutableStateOf<List<DeviceRegistryStore.Card>>(emptyList()) }
    var chosen by remember { mutableStateOf<DeviceRegistryStore.Card?>(null) }
    var error by remember { mutableStateOf("") }
    LaunchedEffect(query, limit) {
        try {
            options = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { DeviceRegistryStore.list(context, query, limit).filter { it.id != card.id } }; error = ""
        } catch (e: Exception) { error = "Не удалось загрузить карточки" }
    }
    AlertDialog(onDismissRequest = close, title = { Text("Объединить с «${card.title}»") }, text = {
        Column {
            Text("Выберите карточку того же устройства. Записи и их источники сохранятся. Позже их можно разделить.")
            OutlinedTextField(query, { query = it; limit = 100; chosen = null }, label = { Text("Имя или адрес") }, singleLine = true)
            if (error.isNotEmpty()) Text(error)
            LazyColumn(Modifier.heightIn(max = 260.dp)) {
                items(options, key = { it.id }) { other ->
                    Row(Modifier.fillMaxWidth().clickable { chosen = other }.padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                        RadioButton(chosen?.id == other.id, { chosen = other })
                        Column { Text(other.title, maxLines = 1, overflow = TextOverflow.Ellipsis); Text(other.addresses, style = MaterialTheme.typography.labelSmall) }
                    }
                }
                if (options.size >= limit - 1) item { TextButton(onClick = { limit += 100 }) { Text("Показать ещё") } }
            }
        }
    }, confirmButton = { TextButton(onClick = { chosen?.let { vm.mergeCards(card.id, it.id) }; close() }, enabled = chosen != null) { Text("Объединить") } }, dismissButton = { TextButton(onClick = close) { Text("Отмена") } })
}
