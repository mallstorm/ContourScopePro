package ms.contour.scope.net

import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.LinkProperties
import android.net.NetworkRequest
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import ms.contour.scope.DeviceRegistryStore
import kotlinx.coroutines.withContext
import ms.contour.scope.ConnectionProfileStore
import ms.contour.scope.DeviceInventoryStore
import ms.contour.scope.EndpointProbe
import ms.contour.scope.Models
import ms.contour.scope.NetworkDiscoveryEngine
import ms.contour.scope.ScanService
import ms.contour.scope.ScannerEngine
import ms.contour.scope.ServiceEndpoint
import ms.contour.scope.SettingsStore
import ms.contour.scope.ip.IpTools
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress

/** Готовые наборы портов для сканера — чтобы не вспоминать номера. */
class PortPreset(val title: String, val ports: String)

val PORT_PRESETS = listOf(
    PortPreset("Популярные", "21,22,23,25,53,80,110,139,143,443,445,554,1883,1900,3389,5900,8000,8080,8443"),
    PortPreset("Сайты", "80,81,443,3000,5000,8000,8008,8080,8081,8088,8443,8888,9000"),
    PortPreset("Камеры и ТВ", "80,443,554,1935,4022,8000,8080,8554,8899,34567,37777"),
    PortPreset("Удалённый доступ", "22,23,3389,5900,5901,5938,8291"),
    PortPreset("Все до 1024", "1-1024")
)

/** Протоколы, для которых в приложении есть свой клиент. */
class Proto(val id: String, val title: String, val port: Int)

val PROTOCOLS = listOf(
    Proto("SSH", "SSH — терминал", 22), Proto("SFTP", "SFTP — файлы", 22), Proto("FTP", "FTP — файлы", 21), Proto("FTPS", "FTPS — файлы", 990),
    Proto("WEBDAV", "WebDAV — файлы", 80), Proto("HTTP", "Веб-страница (HTTP)", 80), Proto("HTTPS", "Веб-страница (HTTPS)", 443),
    Proto("RDP", "RDP — рабочий стол Windows", 3389), Proto("VNC", "VNC — удалённый экран", 5900), Proto("TELNET", "Telnet — консоль оборудования", 23), Proto("RTSP", "RTSP — видеопоток", 554), Proto("ONVIF", "ONVIF — камера", 80),
    Proto("SNMP", "SNMP — оборудование", 161), Proto("MQTT", "MQTT — умный дом", 1883)
)

class WolEntry(val name: String, val mac: String, val ip: String = "")

class NetViewModel(app: Application) : AndroidViewModel(app) {
    private val context: Context get() = getApplication()
    private val main = Handler(Looper.getMainLooper())

    var cards by mutableStateOf<List<DeviceRegistryStore.Card>>(emptyList()); private set
    var cardCount by mutableStateOf(0); private set
    var cardsLoading by mutableStateOf(false); private set
    var cardsError by mutableStateOf(""); private set
    var cardQuery by mutableStateOf(""); private set
    var cardLimit by mutableStateOf(100); private set
    var selectedCard by mutableStateOf<DeviceRegistryStore.Card?>(null); private set
    private var selectedCardId: String? = null
    private var detailLimit = 100
    private val registryMutex = Mutex()

    private suspend fun readCards() {
        val wantedId = selectedCardId
        val result = withContext(Dispatchers.IO) {
            Triple(DeviceRegistryStore.list(context, cardQuery, cardLimit), DeviceRegistryStore.count(context),
                wantedId?.let { DeviceRegistryStore.get(context, it, detailLimit) })
        }
        cards = result.first; cardCount = result.second
        if (selectedCardId == wantedId) selectedCard = result.third
    }
    fun refreshCards(sync: Boolean = true) {
        viewModelScope.launch {
            registryMutex.withLock {
                cardsLoading = true
                try {
                    if (sync) withContext(Dispatchers.IO) { DeviceRegistryStore.sync(context) }
                    readCards(); cardsError = ""
                } catch (e: Exception) { cardsError = e.message ?: "Не удалось загрузить карточки" }
                finally { cardsLoading = false }
            }
        }
    }
    fun searchCards(query: String) { cardQuery = query; cardLimit = 100; refreshCards(false) }
    fun moreCards() { cardLimit += 100; refreshCards(false) }
    fun showCard(id: String) { selectedCardId = id; detailLimit = 100; refreshCards(false) }
    fun closeCard() { selectedCardId = null; selectedCard = null }
    fun moreObservations() { detailLimit += 100; refreshCards(false) }
    private fun changeCard(action: () -> Unit) {
        viewModelScope.launch {
            registryMutex.withLock {
                try { withContext(Dispatchers.IO) { action() }; readCards(); cardsError = "" }
                catch (e: Exception) { cardsError = e.message ?: "Не удалось изменить карточку" }
            }
        }
    }
    fun clearDeviceArchive() {
        if (discovering || scan.active) return
        changeCard { DeviceRegistryStore.clearArchive(context) }
        live.clear()
        discoveryTime = 0L
        latest = null
        previous = null
        snapshotCount = 0
    }
    fun renameCard(id: String, name: String) = changeCard { DeviceRegistryStore.rename(context, id, name) }
    fun mergeCards(target: String, other: String) = changeCard { DeviceRegistryStore.merge(context, target, other) }
    fun splitCard(id: String, observations: List<String>, name: String) = changeCard { DeviceRegistryStore.split(context, id, observations, name) }

    // ---------- Устройства рядом ----------
    var discovering by mutableStateOf(false); private set
    var discoveryStatus by mutableStateOf(""); private set
    var discoveryError by mutableStateOf(""); private set
    val live = mutableStateListOf<Models.DiscoveredDevice>()
    var latest by mutableStateOf<DeviceInventoryStore.Snapshot?>(null); private set
    var previous by mutableStateOf<DeviceInventoryStore.Snapshot?>(null); private set
    var snapshotCount by mutableStateOf(0); private set
    var aliasVersion by mutableStateOf(0); private set
    private var task: NetworkDiscoveryEngine.Task? = null

    fun loadSnapshots() {
        val list = try { DeviceInventoryStore.list(context) } catch (e: Exception) { emptyList() }
        latest = list.getOrNull(0); previous = list.getOrNull(1); snapshotCount = list.size
    }

    private val connectivity get() = context.getSystemService(ConnectivityManager::class.java)
    internal var lan by mutableStateOf<LocalLan?>(null); private set
    var connectionLabel by mutableStateOf(""); private set
    var discoveryTime by mutableStateOf(0L); private set
    private var discoveryGeneration = 0
    private fun watchNetworks() = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) { main.post { updateLan() } }
        override fun onLost(network: Network) { main.post { updateLan() } }
        override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) { main.post { updateLan() } }
        override fun onLinkPropertiesChanged(network: Network, properties: LinkProperties) { main.post { updateLan() } }
    }
    private val defaultCallback = watchNetworks()
    private val lanCallback = watchNetworks()
    private var cleared = false

    fun updateLan() {
        if (cleared) return
        val manager = connectivity
        val next = manager?.let { runCatching { findLocalLan(it) }.getOrNull() }
        connectionLabel = if (next != null) next.description + " · " + next.subnet +
            (if (next.ipv6Available && next.scanSubnet.isNotBlank()) " · IPv6" else "") else {
            val caps = manager?.activeNetwork?.let { manager.getNetworkCapabilities(it) }
            when {
                caps?.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) == true -> "Мобильная сеть"
                caps?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true -> "VPN · локальная сеть не определена"
                else -> "Wi-Fi или Ethernet не подключены"
            }
        }
        if (lan != next) {
            val wasSearching = discovering
            lan = next
            discoveryGeneration++
            task?.cancel()
            task = null
            discovering = false
            live.clear()
            discoveryTime = 0L
            discoveryStatus = ""
            discoveryError = if (wasSearching) "Подключение изменилось. Запустите поиск для новой сети." else ""
        }
    }

    fun startDiscovery() {
        updateLan()
        if (discovering) return
        if (!LocalNetworkAccess.allowed(context)) {
            discoveryError = "Разреши доступ к локальной сети в настройках Android."
            return
        }
        val target = lan ?: run {
            discoveryError = "Для поиска устройств подключитесь к Wi-Fi или Ethernet."
            return
        }
        val generation = ++discoveryGeneration
        discovering = true
        discoveryError = ""
        discoveryStatus = "Ищем устройства"
        discoveryTime = 0L
        live.clear()
        task = NetworkDiscoveryEngine.start(context, target.network, object : NetworkDiscoveryEngine.Listener {
            override fun onStatus(status: String?) {
                main.post { if (generation == discoveryGeneration) discoveryStatus = status.orEmpty() }
            }
            override fun onDevice(device: Models.DiscoveredDevice?) {
                if (device != null) main.post { if (generation == discoveryGeneration) live.add(device) }
            }
            override fun onComplete(devices: MutableList<Models.DiscoveredDevice>?, cancelled: Boolean, error: String?) {
                main.post {
                    updateLan()
                    if (generation != discoveryGeneration) return@post
                    viewModelScope.launch {
                        val finishedAt = System.currentTimeMillis()
                        val storageError = withContext(Dispatchers.IO) {
                            try {
                                if (!devices.isNullOrEmpty()) DeviceInventoryStore.saveSnapshot(context, devices, "LAN Discovery")
                                ""
                            } catch (e: Exception) { "Не удалось сохранить результаты поиска" }
                        }
                        if (generation != discoveryGeneration) return@launch
                        discovering = false
                        discoveryError = listOf(error.orEmpty(), storageError).filter(String::isNotBlank).joinToString(" · ")
                        live.clear()
                        live.addAll(devices.orEmpty())
                        discoveryTime = if (!cancelled && (error.isNullOrBlank() || live.isNotEmpty())) finishedAt else 0L
                        loadSnapshots()
                        refreshCards()
                        discoveryStatus = if (cancelled) "Поиск остановлен" else ""
                    }
                }
            }
        })
    }

    fun stopDiscovery() { task?.cancel() }

    fun aggregates(snapshot: DeviceInventoryStore.Snapshot?): List<DeviceInventoryStore.Aggregate> =
        try { DeviceInventoryStore.aggregate(context, snapshot) } catch (e: Exception) { emptyList() }

    fun liveAggregates(): List<DeviceInventoryStore.Aggregate> {
        val snap = DeviceInventoryStore.Snapshot(); snap.devices.addAll(live)
        return aggregates(snap)
    }

    fun rename(ip: String, alias: String) { DeviceInventoryStore.setAlias(context, ip, alias.trim()); aliasVersion++ }
    fun clearSnapshots() { DeviceInventoryStore.clear(context); loadSnapshots() }

    // ---------- Сканер ----------
    var targets by mutableStateOf("")
    var ports by mutableStateOf(PORT_PRESETS[0].ports)
    var extended by mutableStateOf(false)
    var scan by mutableStateOf(ScanService.snapshot()); private set
    private val observer = ScanService.Observer { s -> main.post { val finished = s.completed && (!scan.completed || scan.startedAt != s.startedAt); scan = s; if (finished) refreshCards() } }

    override fun onCleared() {
        cleared = true
        discoveryGeneration++
        ScanService.unregister(observer)
        task?.cancel()
        connectivity?.let { manager ->
            runCatching { manager.unregisterNetworkCallback(defaultCallback) }
            runCatching { manager.unregisterNetworkCallback(lanCallback) }
        }
        super.onCleared()
    }

    /** Ограниченный диапазон для поля целей. Туннель и сотовый интерфейс исключены. */
    fun localSubnet(): String = connectivity?.let { runCatching { findLocalLan(it)?.scanSubnet }.getOrNull() }.orEmpty()

    class Plan(val hosts: Int, val ports: Int, val probes: Long, val needsConfirm: Boolean)

    /** Проверяет задание так же, как прежний сканер; бросает исключение с понятным текстом. */
    fun plan(): Plan {
        val hosts = ScannerEngine.parseTargets(targets, if (extended) ScannerEngine.EXTENDED_MAX_HOSTS else ScannerEngine.STANDARD_MAX_HOSTS)
        val parsed = ScannerEngine.parsePorts(ports, if (extended) ScannerEngine.EXTENDED_MAX_PORTS else ScannerEngine.STANDARD_MAX_PORTS)
        val probes = hosts.size.toLong() * parsed.size.toLong()
        val max = (if (extended) ScannerEngine.EXTENDED_MAX_PROBES else ScannerEngine.STANDARD_MAX_PROBES).toLong()
        if (probes > max) throw IllegalArgumentException("Слишком большое задание: $probes проверок при пределе $max. Уменьшите число адресов или портов.")
        if (extended && !ScannerEngine.allTargetsPrivateOrLocal(hosts)) throw IllegalArgumentException("Расширенный режим работает только для адресов вашей локальной сети.")
        return Plan(hosts.size, parsed.size, probes, SettingsStore.confirmLargeTasks(context) && probes > 250000)
    }

    fun startScan() {
        val i = Intent(context, ScanService::class.java).setAction(ScanService.ACTION_START)
            .putExtra(ScanService.EXTRA_TARGETS, targets.trim()).putExtra(ScanService.EXTRA_PORTS, ports.trim())
            .putExtra(ScanService.EXTRA_TIMEOUT, SettingsStore.scannerTimeoutMs(context))
            .putExtra(ScanService.EXTRA_CONCURRENCY, SettingsStore.scannerConcurrency(context))
            .putExtra(ScanService.EXTRA_DELAY_MS, SettingsStore.scannerDelayMs(context))
            .putExtra(ScanService.EXTRA_DETECT, SettingsStore.scannerDetectServices(context))
            .putExtra(ScanService.EXTRA_EXTENDED_PRIVATE, extended)
        context.startForegroundService(i)
    }

    fun scanCommand(action: String) { context.startService(Intent(context, ScanService::class.java).setAction(action)) }

    // ---------- Подключения ----------
    var profiles by mutableStateOf<List<ConnectionProfileStore.Profile>>(emptyList()); private set
    val checking = mutableStateListOf<String>()

    fun loadProfiles() { profiles = try { ConnectionProfileStore.list(context) } catch (e: Exception) { emptyList() }; refreshCards() }

    fun addProfile(proto: Proto, host: String, port: Int, name: String) {
        val e = ServiceEndpoint()
        e.protocol = proto.id; e.host = host.trim(); e.port = port; e.service = proto.id
        e.displayName = name.trim(); e.resourceType = proto.title
        e.uri = try { ServiceEndpoint.buildUri(proto.id, e.host, port, "") ?: "" } catch (ex: Exception) { "" }
        ConnectionProfileStore.save(context, e); loadProfiles()
    }

    fun updateProfile(p: ConnectionProfileStore.Profile, name: String, notes: String, tags: String, pinned: Boolean) {
        ConnectionProfileStore.updateMetadata(context, p.id, name.trim(), notes.trim(), tags.trim(), pinned); loadProfiles()
    }

    fun removeProfile(p: ConnectionProfileStore.Profile) { ConnectionProfileStore.remove(context, p.id); NetMonitor.reschedule(context); loadProfiles() }

    fun toggleMonitored(p: ConnectionProfileStore.Profile) {
        ConnectionProfileStore.setMonitored(context, p.id, !p.monitored)
        NetMonitor.reschedule(context)
        loadProfiles()
    }

    fun check(p: ConnectionProfileStore.Profile) {
        if (checking.contains(p.id)) return
        checking.add(p.id)
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                try { ConnectionProfileStore.updateHealth(context, p.id, EndpointProbe.probe(p.endpoint(), 2500)) } catch (e: Exception) { }
            }
            checking.remove(p.id); loadProfiles()
        }
    }

    fun checkAll() { profiles.forEach { check(it) } }

    // ---------- Включение по сети (Wake-on-LAN) ----------
    var wol by mutableStateOf<List<WolEntry>>(emptyList()); private set
    private val wolPrefs get() = context.getSharedPreferences("wake_on_lan", Context.MODE_PRIVATE)

    // Kotlin выполняет инициализаторы полей и init сверху вниз. Загрузка данных
    // должна идти после создания всех State, в которые она записывает значения.
    init {
        loadSnapshots(); loadProfiles(); loadWol()
        if (scan.targetExpression.isNotEmpty()) { targets = scan.targetExpression; ports = scan.portExpression }
        else targets = localSubnet()
        ScanService.register(observer)
        updateLan()
        connectivity?.let { manager ->
            runCatching { manager.registerDefaultNetworkCallback(defaultCallback) }
            runCatching {
                val lanRequest = NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                    .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET).build()
                manager.registerNetworkCallback(lanRequest, lanCallback)
            }
        }
    }

    private fun loadWol() {
        wol = (wolPrefs.getString("items", "") ?: "").split('\n').mapNotNull {
            val parts = it.split('\t'); if (parts.size >= 2 && parts[1].isNotEmpty()) WolEntry(parts[0], parts[1], parts.getOrElse(2) { "" }) else null
        }
    }

    private fun saveWol(list: List<WolEntry>) {
        wolPrefs.edit().putString("items", list.joinToString("\n") { it.name.replace('\t', ' ').replace('\n', ' ') + "\t" + it.mac + "\t" + it.ip }).apply(); wol = list
    }

    fun addWol(name: String, mac: String, ip: String = ""): Boolean {
        val clean = normalizeMac(mac) ?: return false
        saveWol(wol.filter { it.mac != clean } + WolEntry(name.trim().ifEmpty { clean }, clean, ip.trim())); return true
    }

    fun removeWol(entry: WolEntry) = saveWol(wol.filter { it.mac != entry.mac })

    /** Отправляет magic-пакет и, если указан IP, ждёт до 25 с ответа устройства, чтобы подтвердить пробуждение. */
    fun wake(entry: WolEntry, onStatus: (String) -> Unit) {
        viewModelScope.launch {
            val sent = withContext(Dispatchers.IO) { sendMagic(entry.mac, localSubnet()) }
            if (!sent) { onStatus("Не удалось отправить сигнал: проверьте Wi-Fi"); return@launch }
            if (entry.ip.isBlank()) { onStatus("Сигнал отправлен"); return@launch }
            onStatus("Сигнал отправлен, ждём, когда устройство поднимется…")
            val woke = withContext(Dispatchers.IO) {
                val deadline = System.currentTimeMillis() + 25_000
                var ok = false
                while (System.currentTimeMillis() < deadline && !ok) {
                    ok = IpTools.tcpPing(entry.ip, 1, 1200).ok
                    if (!ok) Thread.sleep(1500)
                }
                ok
            }
            onStatus(if (woke) "Устройство ответило — проснулось" else "Сигнал отправлен, но устройство пока не отвечает")
        }
    }

    companion object {
        fun normalizeMac(raw: String): String? {
            val hex = raw.filter { it.isLetterOrDigit() }.uppercase()
            if (hex.length != 12 || hex.any { it !in "0123456789ABCDEF" }) return null
            return hex.chunked(2).joinToString(":")
        }

        /** «Волшебный пакет»: 6 байт FF и 16 повторов MAC-адреса, на широковещательные адреса. */
        fun magicPacket(mac: String): ByteArray {
            val m = mac.split(":").map { it.toInt(16).toByte() }
            val data = ByteArray(6 + 16 * 6) { 0xFF.toByte() }
            for (i in 0 until 16) for (j in 0 until 6) data[6 + i * 6 + j] = m[j]
            return data
        }

        fun sendMagic(mac: String, subnet: String): Boolean = try {
            val data = magicPacket(mac)
            val targets = ArrayList<String>(); targets.add("255.255.255.255")
            if (subnet.endsWith(".0/24")) targets.add(subnet.removeSuffix("0/24") + "255")
            DatagramSocket().use { socket ->
                socket.broadcast = true
                for (t in targets) for (port in intArrayOf(9, 7)) socket.send(DatagramPacket(data, data.size, InetAddress.getByName(t), port))
            }
            true
        } catch (e: Exception) { false }
    }
}
