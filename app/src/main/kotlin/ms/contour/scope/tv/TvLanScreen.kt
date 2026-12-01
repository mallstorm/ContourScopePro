@file:OptIn(ExperimentalMaterial3Api::class)

package ms.contour.scope.tv

import ms.contour.scope.net.ScanTuningControls
import ms.contour.scope.design.BigField
import ms.contour.scope.design.ErrorCard
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import android.content.Context
import android.net.wifi.WifiManager
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.IptvTargets
import kotlinx.coroutines.Job
import ms.contour.scope.IptvEngine
import ms.contour.scope.Models
import ms.contour.scope.ScannerEngine
import ms.contour.scope.SettingsStore
import ms.contour.scope.net.NetViewModel

/** Телевидение от провайдера в домашней сети: поиск шлюза udpxy и каналов, которые сеть объявляет сама (SAP). */
@Composable
fun TvLanScreen(net: NetViewModel = viewModel()) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val t = tones
    var targets by remember { mutableStateOf(net.localSubnet()) }
    var ports by remember { mutableStateOf("4022,8080,81,80") }
    var searching by remember { mutableStateOf(false) }
    var searchJob by remember { mutableStateOf<Job?>(null) }
    var status by remember { mutableStateOf("") }
    var error by remember { mutableStateOf("") }
    val gateways = remember { mutableStateListOf<Models.UdpxyEndpoint>() }
    var current by remember { mutableStateOf("") }
    var listening by remember { mutableStateOf(false) }
    var sapStatus by remember { mutableStateOf("") }
    val announced = remember { mutableStateListOf<Models.IptvChannel>() }
    LaunchedEffect(Unit) { withContext(Dispatchers.IO) { TvStore.load(context.applicationContext) }; current = TvStore.udpxyBase }

    fun choose(base: String) = scope.launch {
        withContext(Dispatchers.IO) { TvStore.udpxyBase = base; TvStore.save(context.applicationContext) }
        current = base; TvViewModel.externalChange++
        toast(context, if (base.isEmpty()) "Шлюз отключён" else "Шлюз выбран: каналы пойдут через него")
    }

    fun findGateways() = scope.launch {
        searching = true; error = ""; gateways.clear(); status = "Готовим список адресов…"
        val workers = SettingsStore.scannerConcurrency(context); val delay = SettingsStore.scannerDelayMs(context)
        val job = coroutineContext[Job]
        try { withContext(Dispatchers.IO) {
            try {
                val hosts = IptvTargets.parse(targets); val list = ScannerEngine.parsePorts(ports)
                IptvEngine.discoverUdpxy(hosts, list, 900, workers,
                    delay.toLong(), object : IptvEngine.DiscoveryListener {
                    override fun onProgress(completed: Long, total: Long, currentHost: String?) { status = "Проверено $completed из $total" }
                    override fun isCancelled(): Boolean = job?.isActive == false
                    override fun onFound(endpoint: Models.UdpxyEndpoint?) { if (endpoint != null) scope.launch { gateways.add(endpoint) } }
                })
            } catch (e: Exception) { if (job?.isActive != false) error = e.message ?: "Проверьте адреса и порты" }
        }
        } finally { searching = false }
        status = if (gateways.isEmpty() && error.isEmpty()) "Шлюз не найден. Возможно, провайдер его не использует — тогда каналы открываются напрямую." else ""
    }.also { searchJob = it }

    fun listen() = scope.launch {
        listening = true; announced.clear(); sapStatus = "Слушаем сеть 8 секунд…"
        val lock = try { (context.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager).createMulticastLock("contour-sap").apply { setReferenceCounted(false); acquire() } } catch (e: Exception) { null }
        withContext(Dispatchers.IO) {
            try {
                IptvEngine.discoverSap(8, object : IptvEngine.SapListener {
                    override fun onChannel(channel: Models.IptvChannel?) { if (channel != null) scope.launch { announced.add(channel) } }
                    override fun onStatus(value: String?) { }
                })
            } catch (e: Exception) { }
        }
        try { lock?.release() } catch (e: Exception) { }
        listening = false; sapStatus = if (announced.isEmpty()) "Сеть не объявляет каналы. Это нормально: так делают не все провайдеры." else ""
    }

    fun addAnnounced() = scope.launch {
        val count = withContext(Dispatchers.IO) {
            val list = announced.filter { it.sourceUrl.isNotEmpty() }.map { src ->
                Channel().apply { name = src.name.ifEmpty { src.sourceUrl }; group = src.group.ifEmpty { "Локальная сеть" }; logo = src.logoUrl; url = src.sourceUrl; id = Playlist.channelId(url, name) }
            }
            val n = TvStore.putSource(TvSource("sap", "Каналы из локальной сети", "import", ""), PlaylistData(list, emptyList()))
            TvStore.save(context.applicationContext); n
        }
        TvViewModel.externalChange++
        toast(context, "Добавлено каналов: $count. Они появились на вкладке «ТВ».")
    }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 12.dp).padding(bottom = 28.dp)) {
        Text("Локальные и разрешённые публичные IPTV-источники. SAP/UDP-мультикаст работает только внутри сети провайдера, а HTTP/HTTPS можно проверять через поиск по маске.", style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 8.dp))

        Button(onClick = { context.startActivity(ms.contour.scope.core.Screens.tool(context).putExtra("screen", "tvmask")) }, modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
            Icon(Icons.Rounded.ManageSearch, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Поиск потока по маске ссылки")
        }

        SectionTitle("Шлюз UDPXY · локальный или публичный")
        SoftCard {
            Text("Шлюз на роутере превращает «сырой» поток провайдера в обычную ссылку, которую может открыть плеер.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (current.isNotEmpty()) {
                Row(Modifier.padding(top = 10.dp), verticalAlignment = Alignment.CenterVertically) {
                    Pill("Выбран", t.good, t.goodSoft, icon = Icons.Rounded.Check)
                    Spacer(Modifier.width(8.dp))
                    Text(current, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                    TextButton(onClick = { choose("") }) { Text("Отключить") }
                }
            }
            Spacer(Modifier.height(10.dp))
            BigField(targets, { targets = it }, "IP / домен / CIDR: 192.168.1.0/24, 85.14.32.26", leading = Icons.Rounded.Lan, mono = true)
            Spacer(Modifier.height(8.dp))
            BigField(ports, { ports = it }, "Порты", leading = Icons.Rounded.Tag, keyboard = KeyboardType.Ascii, mono = true)
            Spacer(Modifier.height(12.dp))
            Text("UDPXY: частные и публичные адреса, HTTP/HTTPS. Для внешних узлов — до 256 за запуск. Проверяйте только разрешённые ресурсы.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 8.dp))
            ScanTuningControls(enabled = !searching)
            Button(onClick = { findGateways() }, enabled = !searching && targets.isNotBlank(), modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
                Icon(Icons.Rounded.Search, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text(if (searching) "Ищем…" else "Найти шлюз")
            }
            if (searching) TextButton(onClick = { searchJob?.cancel(); status = "Поиск остановлен" }) { Text("Остановить поиск") }
            if (searching) LinearProgressIndicator(Modifier.fillMaxWidth().padding(top = 8.dp))
            if (status.isNotEmpty()) Text(status, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 6.dp))
        }
        if (error.isNotEmpty()) { Spacer(Modifier.height(8.dp)); ErrorCard(error) }
        gateways.forEach { g ->
            Spacer(Modifier.height(8.dp))
            SoftCard(padding = 14.dp) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    IconBadge(Icons.Rounded.Router, t.tv, t.tvSoft, 42.dp)
                    Spacer(Modifier.width(12.dp))
                    Column(Modifier.weight(1f)) {
                        Text(g.host + ":" + g.port, style = MaterialTheme.typography.titleSmall, fontFamily = FontFamily.Monospace)
                        Text((if (g.confirmed) "Подтверждён" else "Похож на шлюз") + (if (g.version.isNotEmpty()) " · версия " + g.version else "") + " · ${g.latencyMs} мс",
                            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    if (current == g.baseUrl) Pill("Выбран", t.good, t.goodSoft) else Button(onClick = { choose(g.baseUrl) }) { Text("Выбрать") }
                }
            }
        }

        SectionTitle("Каналы, которые объявляет сеть")
        SoftCard {
            Text("Некоторые провайдеры сами рассылают список каналов по сети. Приложение только слушает, ничего не отправляя.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Button(onClick = { listen() }, enabled = !listening, modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
                Icon(Icons.Rounded.Hearing, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text(if (listening) "Слушаем…" else "Послушать сеть")
            }
            if (listening) LinearProgressIndicator(Modifier.fillMaxWidth().padding(top = 8.dp))
            if (sapStatus.isNotEmpty()) Text(sapStatus, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 6.dp))
            if (announced.isNotEmpty()) {
                Text("Найдено каналов: ${announced.size}", style = MaterialTheme.typography.titleSmall, modifier = Modifier.padding(top = 10.dp))
                announced.take(60).forEach { c ->
                    Row(Modifier.fillMaxWidth().padding(vertical = 4.dp)) {
                        Text(c.name.ifEmpty { "Без названия" }, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(c.sourceUrl.substringAfter("@"), style = MaterialTheme.typography.labelSmall, fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.outline)
                    }
                }
                if (!listening) Button(onClick = { addAnnounced() }, modifier = Modifier.fillMaxWidth().padding(top = 8.dp)) { Text("Добавить в мои каналы") }
            }
        }
    }
}
