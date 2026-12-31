package ms.contour.scope.net

import android.app.Application
import android.app.Activity
import ms.contour.scope.NetworkScope
import ms.contour.scope.ProtocolRouter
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
import kotlinx.coroutines.Job
import kotlinx.coroutines.CancellationException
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
    fun closeCard() { selectedCardId = null; selectedCard = null; refreshLiveHistory() }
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
        closeLiveDevice()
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
    private var discoveryJob: Job? = null
    private var discoveryTaskId = 0L
    @Volatile private var discoveryOwner: LocalDiscoveryPolicy.Owner? = null
    @Volatile private var discoveryTarget: LocalLan? = null
    internal var gatewayObservation by mutableStateOf<GatewayObservation?>(null); private set
    internal var presenceResult by mutableStateOf<PresenceResult?>(null); private set

    internal var liveSelectedIp by mutableStateOf<String?>(null); private set
    internal var livePortRunning by mutableStateOf(false); private set
    internal var livePortStatus by mutableStateOf(""); private set
    internal var livePortServices by mutableStateOf<List<LiveService>>(emptyList()); private set
    internal var liveHistoryCards by mutableStateOf<List<DeviceRegistryStore.Card>>(emptyList()); private set
    private var liveHistoryStamp=0L
    private var liveHistoryJob:Job?=null
    private val extraLiveHistory=mutableMapOf<String,Triple<String,String,Long>>()
    private var livePortTask:ScannerEngine.Task?=null
    private var livePortOwner:LocalDiscoveryPolicy.Owner?=null
    private var livePortCloseable:java.io.Closeable?=null
    private var livePortGeneration=0L
    private var livePortJob:Job?=null
    internal var liveDeviceDescription by mutableStateOf<GatewayObservation?>(null);private set

    fun loadSnapshots() {
        val list = try { DeviceInventoryStore.list(context) } catch (e: Exception) { emptyList() }
        latest = list.getOrNull(0); previous = list.getOrNull(1); snapshotCount = list.size
    }

    private val connectivity get() = context.getSystemService(ConnectivityManager::class.java)
    internal var lan by mutableStateOf<LocalLan?>(null); private set
    var connectionLabel by mutableStateOf(""); private set
    var discoveryTime by mutableStateOf(0L); private set
    private var discoveryGeneration = 0
    private fun networkEvent(network: Network, lost: Boolean = false, properties: LinkProperties? = null) {
        val target = discoveryTarget
        val owner = discoveryOwner
        // The callback itself latches an observed transition, even if A returns
        // before a queued main-thread update. Never authorize A→B→A resurrection.
        if (owner != null && target != null && target.network == network &&
            (lost || properties != null && localLinkSignature(properties) != target.linkSignature)) owner.cancel()
        if (owner != null) owner.valid()
        main.post {
            updateLan()
            if (owner != null && discoveryOwner === owner && !owner.valid())
                revokeDiscovery("Подключение изменилось. Запустите поиск для новой сети.")
        }
    }
    private fun watchNetworks() = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) { networkEvent(network) }
        override fun onLost(network: Network) { networkEvent(network, lost = true) }
        override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) { networkEvent(network) }
        override fun onLinkPropertiesChanged(network: Network, properties: LinkProperties) { networkEvent(network, properties = properties) }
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
            val hadResults = discovering || discoveryOwner != null
            lan = next
            revokeDiscovery(if (hadResults) "Подключение изменилось. Запустите поиск для новой сети." else "")
        }
    }

    private fun revokeDiscovery(message: String = "") {
        discoveryGeneration++
        val runningTask=discoveryTaskId;discoveryTaskId=0
        closeLiveDevice();liveHistoryStamp=0;extraLiveHistory.clear()
        discoveryOwner?.cancel(); discoveryOwner = null; discoveryTarget = null
        task?.cancel(); task = null
        discoveryJob?.cancel(); discoveryJob = null
        if(runningTask>0)ms.contour.scope.core.TaskCenter.cancel(runningTask)
        discovering = false; live.clear(); gatewayObservation = null; presenceResult = null
        discoveryTime = 0L; discoveryStatus = ""; discoveryError = message
    }

    fun startDiscovery() = startDiscovery(false)
    fun startDiscovery(extendedPresence: Boolean) {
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
        if (extendedPresence && !target.extendedSupported) {
            discoveryError = "Расширенный поиск только для частной локальной IPv4 сети /16–/30 (не более одного /24)."
            return
        }
        revokeDiscovery()
        val generation = ++discoveryGeneration
        val owner = LocalDiscoveryPolicy.Owner {
            LocalNetworkAccess.allowed(context) &&
                connectivity?.let { manager -> runCatching { findLocalLan(manager) }.getOrNull() } == target
        }
        discoveryTarget = target; discoveryOwner = owner
        if (!owner.valid()) { revokeDiscovery("Локальная сеть изменилась."); return }
        discovering = true; discoveryStatus = "Ищем устройства в локальной сети"
        fun current() = generation == discoveryGeneration && discoveryOwner === owner && owner.valid()
        val center=ms.contour.scope.core.TaskCenter
        val workId=center.start(ms.contour.scope.core.TaskCenter.Kind.LAN_DISCOVERY,"Обнаружение устройств",if(extendedPresence)"Расширенный поиск" else "Объявления сервисов"){
            main.post{if(discoveryOwner===owner)revokeDiscovery("Поиск остановлен") else owner.cancel()}
        }
        discoveryTaskId=workId
        task = try { NetworkDiscoveryEngine.start(context, target.network, java.util.function.BooleanSupplier { owner.valid() }, object : NetworkDiscoveryEngine.Listener {
            override fun onStatus(status: String?) {
                main.post { if (current()) { discoveryStatus = status.orEmpty();center.progress(workId,-1f,discoveryStatus) } }
            }
            override fun onDevice(device: Models.DiscoveredDevice?) {
                if (device != null && target.onLink(device.ip)) main.post {
                    if (current() && live.none { it.key() == device.key() }) live.add(device)
                }
            }
            override fun onComplete(devices: MutableList<Models.DiscoveredDevice>?, cancelled: Boolean, error: String?) {
                main.post {
                    updateLan()
                    if (!current() || cancelled) {
                        center.finish(workId,ms.contour.scope.core.TaskCenter.State.CANCELLED,"Поиск остановлен")
                        if (discoveryOwner === owner) revokeDiscovery("Поиск остановлен или сеть изменилась.")
                        return@post
                    }
                    val localDevices = devices.orEmpty().filter { target.onLink(it.ip) }.distinctBy { it.key() }
                    discoveryStatus = "Проверяем адрес шлюза и веб-интерфейс"
                    discoveryJob = viewModelScope.launch {
                        var outcome=ms.contour.scope.core.TaskCenter.State.CANCELLED
                        try {
                            val gateway = withContext(Dispatchers.IO) { ScopedLanDiscovery.gateway(target, localDevices, owner) }
                            if (!current()) return@launch
                            gatewayObservation = gateway
                            if (extendedPresence) {
                                discoveryStatus = "Расширенный поиск: ICMP при разрешении Android и ограниченные TCP-проверки"
                                center.progress(workId,-1f,discoveryStatus)
                                val result = withContext(Dispatchers.IO) {
                                    ScopedLanDiscovery.presence(target, localDevices.map { it.ip }.toSet(), owner)
                                }
                                if (!current()) return@launch
                                presenceResult = result
                            }
                            val finishedAt = System.currentTimeMillis()
                            val storageError = withContext(Dispatchers.IO) {
                                // Only original discovery observations are archived. Never
                                // archive management URL, current phone, or TCP presence.
                                try {
                                    val stamp=if (owner.valid() && localDevices.isNotEmpty()) DeviceInventoryStore.saveSnapshot(context, localDevices, "LAN Discovery").timestamp else 0L
                                    stamp to ""
                                } catch (e: Exception) { 0L to "Не удалось сохранить результаты поиска" }
                            }
                            if (!current()) return@launch
                            discovering = false; task = null; discoveryJob = null
                            liveHistoryStamp=storageError.first
                            discoveryError = listOf(error.orEmpty(), storageError.second).filter(String::isNotBlank).joinToString(" · ")
                            live.clear(); live.addAll(localDevices)
                            discoveryTime = finishedAt; discoveryStatus = ""
                            loadSnapshots(); refreshCards()
                            outcome=if(error.isNullOrBlank() && storageError.second.isBlank())ms.contour.scope.core.TaskCenter.State.DONE else ms.contour.scope.core.TaskCenter.State.FAILED
                        } catch (e: CancellationException) { throw e }
                        catch (e: Exception) {
                            outcome=ms.contour.scope.core.TaskCenter.State.FAILED
                            if (current()) {
                                discovering = false; task = null; discoveryJob = null
                                discoveryStatus = ""; discoveryError = "Не удалось завершить локальный поиск"
                                gatewayObservation = null; presenceResult = null
                            }
                        } finally {
                            center.finish(workId,outcome,when(outcome){
                                ms.contour.scope.core.TaskCenter.State.DONE -> "Поиск завершён"
                                ms.contour.scope.core.TaskCenter.State.FAILED -> "Часть поиска не завершена"
                                else -> "Поиск остановлен"
                            })
                            if(discoveryTaskId==workId)discoveryTaskId=0
                            if (discoveryOwner === owner && !owner.valid()) revokeDiscovery("Локальная сеть изменилась.")
                        }
                    }
                    discoveryJob?.invokeOnCompletion { cause ->
                        if(cause is CancellationException) center.finish(workId,ms.contour.scope.core.TaskCenter.State.CANCELLED,"Поиск остановлен")
                    }
                }
            }
        }) } catch (_:Exception) {
            center.finish(workId,ms.contour.scope.core.TaskCenter.State.FAILED,"Не удалось запустить поиск")
            revokeDiscovery("Не удалось запустить локальный поиск")
            null
        }
    }

    fun stopDiscovery() { revokeDiscovery(); discoveryStatus = "Поиск остановлен" }
    internal fun leaveDiscovery() { stopLivePortCheck(); if (discovering) stopDiscovery() }

    /** Exact same currently selected local network and observed URL, no auto navigation. */
    internal fun openGateway(context: Context): Boolean {
        updateLan()
        val target = lan ?: return false
        val owner = discoveryOwner ?: return false
        val observation = gatewayObservation ?: return false
        val url = observation.web ?: return false
        if (discovering || !owner.valid() || discoveryTarget != target || target.manageableGateway != observation.address ||
            LocalDiscoveryPolicy.endpoint(url.toString(), observation.address) != url || !LocalDiscoveryPolicy.eligibleWebStatus(observation.webCode)) return false
        return runCatching {
            if (!owner.valid()) return@runCatching false
            context.startActivity(Intent(Intent.ACTION_VIEW, android.net.Uri.parse(url.toString())).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            true
        }.getOrDefault(false)
    }

    internal fun currentGatewayForRouter(displayed:String):String?{
        updateLan()
        return lan?.manageableGateway?.takeIf{it==displayed}
    }

    private fun exactLive(ip:String): Pair<LocalLan,LocalDiscoveryPolicy.Owner>? {
        val target=lan ?: return null;val owner=discoveryOwner ?: return null
        if(discovering||discoveryTime<=0||discoveryTarget!=target||!owner.valid()||ip==target.ownIp||!target.onLink(ip)||
            LocalDiscoveryPolicy.ipv4(ip)?.let(LocalDiscoveryPolicy::privateV4)!=true)return null
        if(ip!=gatewayObservation?.address && live.none { it.ip==ip } && ip !in presenceResult?.responses.orEmpty())return null
        return target to owner
    }
    internal fun openLiveDevice(ip:String):Boolean{
        updateLan();if(exactLive(ip)==null)return false
        closeLiveDevice();closeCard();liveSelectedIp=ip;refreshLiveHistory();return true
    }
    internal fun closeLiveDevice(){
        if(liveSelectedIp!=null){selectedCardId=null;selectedCard=null}
        stopLivePortCheck();liveSelectedIp=null;livePortServices=emptyList();liveDeviceDescription=null;livePortStatus=""
        liveHistoryJob?.cancel();liveHistoryJob=null;liveHistoryCards=emptyList()
    }
    internal fun selectedLiveServices():List<LiveService>{
        val ip=liveSelectedIp ?: return emptyList()
        val services=live.filter{it.ip==ip}.mapNotNull{LiveServicePolicy.discovered(it,ip)}.toMutableList()
        gatewayObservation?.takeIf{it.address==ip}?.web?.let{uri->
            val protocol=uri.scheme.uppercase();val port=if(uri.port>0)uri.port else if(protocol=="HTTPS")443 else 80
            services.add(LiveService(ip,port,protocol,LiveEvidence.CONFIRMED,uri.toString()))
        }
        liveDeviceDescription?.takeIf{it.address==ip}?.web?.let{uri->
            val protocol=uri.scheme.uppercase();val port=if(uri.port>0)uri.port else if(protocol=="HTTPS")443 else 80
            services.add(LiveService(ip,port,protocol,LiveEvidence.CONFIRMED,uri.toString()))
        }
        liveDeviceDescription?.takeIf{it.address==ip}?.media?.let{services.add(it)}
        services.addAll(livePortServices);return LiveServicePolicy.merge(services)
    }
    internal fun refreshLiveHistory(){
        val ip=liveSelectedIp ?: return;val (target,owner)=exactLive(ip) ?: return
        liveHistoryJob?.cancel()
        val stamp=liveHistoryStamp;val groups=live.filter{it.ip==ip&&it.scope!=null}.groupBy{it.scope.id}
            .mapValues{(_,rows)->rows.map{d->DeviceRegistryStore.discovery(d,d.scope,stamp).id}}
        val extra=extraLiveHistory[ip];val generation=discoveryGeneration
        liveHistoryJob=viewModelScope.launch{
            val result=withContext(Dispatchers.IO){runCatching{
                val found=mutableListOf<DeviceRegistryStore.Card>()
                if(stamp>0)groups.forEach{(scope,ids)->found.addAll(DeviceRegistryStore.currentCards(context,scope,ip,ids,stamp))}
                extra?.let{found.addAll(DeviceRegistryStore.currentCards(context,it.second,ip,listOf(it.first),it.third))}
                found.distinctBy{it.id}
            }.getOrDefault(emptyList())}
            if(liveSelectedIp==ip&&generation==discoveryGeneration&&discoveryOwner===owner&&owner.valid()&&discoveryTarget==target)liveHistoryCards=result
        }
    }
    internal fun saveLiveHistory(){
        val ip=liveSelectedIp ?: return;val (target,owner)=exactLive(ip) ?: return
        if(liveHistoryCards.isNotEmpty()||extraLiveHistory.containsKey(ip))return
        val scope=NetworkScope.capture(context,target.network);val stamp=System.currentTimeMillis();val generation=discoveryGeneration
        val d=Models.DiscoveredDevice().apply{this.ip=ip;this.scope=scope;protocol="Current LAN presence";port=0;name="";deviceType="Сетевой адрес";evidence="Текущее локальное наблюдение";confidence="low"}
        val observation=DeviceRegistryStore.discovery(d,scope,stamp)
        liveHistoryJob?.cancel();liveHistoryJob=viewModelScope.launch{
            val saved=withContext(Dispatchers.IO){runCatching{if(!owner.valid())return@runCatching false;DeviceRegistryStore.recordBatch(context,listOf(observation));true}.getOrDefault(false)}
            if(saved&&liveSelectedIp==ip&&generation==discoveryGeneration&&owner.valid()){extraLiveHistory[ip]=Triple(observation.id,scope.id,stamp);refreshLiveHistory()}
        }
    }
    internal fun stopLivePortCheck(){
        livePortJob?.cancel();livePortJob=null
        livePortGeneration++;livePortOwner?.cancel();livePortOwner=null;livePortTask?.cancel();livePortTask=null
        livePortCloseable?.let{discoveryOwner?.forget(it)};livePortCloseable=null
        if(livePortRunning)livePortStatus="Проверка остановлена";livePortRunning=false
    }
    internal fun canCheckLiveDescription():Boolean{
        val ip=liveSelectedIp?:return false;val (target,_)=exactLive(ip)?:return false
        return ScopedLanDiscovery.deviceDescriptionUrl(target,ip,live.toList())!=null
    }
    internal fun checkLiveDescription(){
        val ip=liveSelectedIp?:return;val (target,parent)=exactLive(ip)?:return
        if(livePortRunning||!canCheckLiveDescription())return
        stopLivePortCheck();livePortRunning=true;livePortStatus="Читаем объявленное описание выбранного устройства"
        val gen=++livePortGeneration;val owner=LocalDiscoveryPolicy.Owner{parent.valid()};livePortOwner=owner
        val closeable=java.io.Closeable{owner.cancel()};livePortCloseable=closeable
        if(!parent.track(closeable)){stopLivePortCheck();return}
        val devices=live.toList()
        livePortJob=viewModelScope.launch{
            val result=withContext(Dispatchers.IO){ScopedLanDiscovery.observedDeviceDescription(target,ip,devices,owner)}
            if(liveSelectedIp==ip&&livePortGeneration==gen&&livePortOwner===owner&&owner.valid()){
                liveDeviceDescription=result;livePortStatus=if(result!=null)"Описание получено; модель объявлена устройством" else "Описание устройства не подтверждено"
                livePortRunning=false;livePortJob=null;parent.forget(closeable);livePortCloseable=null
            }
        }
    }
    internal fun checkLivePorts(ports:Set<Int>){
        val ip=liveSelectedIp ?: return;val (target,parent)=exactLive(ip) ?: return
        if(livePortRunning||target.prefix !in 1..30||ports.isEmpty()||ports.any{it !in LiveServicePolicy.commonPorts})return
        stopLivePortCheck();livePortServices=emptyList();livePortRunning=true;livePortStatus="Проверяем выбранные порты"
        val gen=++livePortGeneration;val owner=LocalDiscoveryPolicy.Owner{parent.valid()};livePortOwner=owner
        val config=ScannerEngine.Config().apply{boundNetwork=target.network;localSource=target.address;localPrefix=target.prefix;exactOwner=java.util.function.BooleanSupplier{owner.valid()};scopedCommon=true;timeoutMs=650;concurrency=6;detectServices=true}
        fun current()=liveSelectedIp==ip&&livePortGeneration==gen&&livePortOwner===owner&&owner.valid()&&discoveryOwner===parent
        try{
            val task=ScannerEngine.start(listOf(ip),ports.sorted(),config,object:ScannerEngine.Listener{
                override fun onStarted(hosts:Int,ports:Int,total:Int){}
                override fun onProgress(completed:Int,total:Int,openCount:Int,currentTarget:String?){main.post{if(current())livePortStatus="Проверено $completed из $total · открыто $openCount"}}
                override fun onOpen(result:Models.PortResult?){}
                override fun onComplete(results:MutableList<Models.PortResult>?,cancelled:Boolean,durationMs:Long,error:String?){
                    main.post{
                        if(!current())return@post
                        if(cancelled||!error.isNullOrEmpty()){stopLivePortCheck();livePortStatus=if(cancelled)"Проверка остановлена" else "Не удалось завершить проверку";return@post}
                        livePortStatus="Проверяем HTTPS с обычным доверием сертификату"
                        livePortJob=viewModelScope.launch{
                            val observed=withContext(Dispatchers.IO){results.orEmpty().filter{it.open&&it.ip==ip&&it.port in ports}.mapNotNull{r->
                                if(!owner.valid())null else LiveServicePolicy.scanned(r,ip,if(r.port in setOf(443,8443))ScopedLanDiscovery.observedDeviceHttps(target,ip,r.port,owner)?.toString() else null)
                            }}
                            if(current()){
                                livePortServices=observed;livePortRunning=false;livePortStatus="Открытых портов: ${livePortServices.size} · неизвестные протоколы не угаданы"
                                livePortTask=null;livePortJob=null;livePortCloseable?.let{parent.forget(it)};livePortCloseable=null
                            }
                        }
                    }
                }
            })
            livePortTask=task;val closeable=java.io.Closeable{owner.cancel();task.cancel()};livePortCloseable=closeable
            if(!parent.track(closeable))stopLivePortCheck()
        }catch(e:Exception){stopLivePortCheck();livePortStatus="Не удалось запустить проверку"}
    }
    internal fun copyLiveService(context:Context,service:LiveService):Boolean{
        val ip=liveSelectedIp ?: return false;val (_,owner)=exactLive(ip) ?: return false
        if(service !in selectedLiveServices()||service.uri==null||!owner.valid())return false
        return runCatching{ProtocolRouter.copy(context,service.uri);true}.getOrDefault(false)
    }
    internal fun saveLiveService(service:LiveService):Boolean{
        val ip=liveSelectedIp ?: return false;val (target,owner)=exactLive(ip) ?: return false
        if(service !in selectedLiveServices()||service.uri==null||!owner.valid())return false
        return runCatching{ConnectionProfileStore.save(context,service.endpoint(NetworkScope.capture(context,target.network)));true}.getOrDefault(false)
    }
    internal fun openLiveService(activity:Activity,service:LiveService,inContour:Boolean=false):Boolean{
        updateLan();val ip=liveSelectedIp ?: return false;val (target,owner)=exactLive(ip) ?: return false
        if(service !in selectedLiveServices()||service.uri==null||service.host!=ip||!owner.valid())return false
        return runCatching{
            if(!owner.valid())return@runCatching false
            if(inContour){
                if(service.protocol in setOf("HTTP","HTTPS")){ProtocolRouter.openBuiltIn(activity,service.endpoint(NetworkScope.capture(context,target.network)));return@runCatching true}
                if(service.protocol !in setOf("ONVIF","RDP","VNC","TELNET","MQTT","SSH","SFTP","FTP","FTPS","WEBDAV","SNMP","DLNA"))return@runCatching false
                val scope=NetworkScope.capture(context,target.network);val ep=service.endpoint(scope)
                val permit=LiveLaunchPermit(service,target,owner,scope);if(!permit.valid(ep))return@runCatching false
                val intent=Intent().setClassName(activity,"ms.contour.scope.client.ClientActivity")
                ep.put(intent);val token=LiveLaunchRegistry.issue(permit);intent.putExtra(LiveLaunchRegistry.EXTRA,token)
                try{activity.startActivity(intent)}catch(e:Exception){LiveLaunchRegistry.discard(token);throw e}
                return@runCatching true
            }
            val intent=Intent(Intent.ACTION_VIEW,android.net.Uri.parse(service.uri)).addCategory(Intent.CATEGORY_BROWSABLE)
            activity.startActivity(Intent.createChooser(intent,"Открыть ${service.protocol}"));true
        }.getOrDefault(false)
    }

    internal fun openLiveRtsp(activity:Activity,service:LiveService,path:String,builtIn:Boolean):Boolean{
        updateLan();val ip=liveSelectedIp?:return false;val (_,owner)=exactLive(ip)?:return false
        if(service.protocol!="RTSP"||service.host!=ip||service.evidence==LiveEvidence.TCP_ONLY||service !in selectedLiveServices())return false
        val uri=LiveServicePolicy.rtspPath(ip,service.port,path)?:return false
        return runCatching{
            if(!owner.valid())return@runCatching false
            val intent=if(builtIn)Intent().setClassName(activity,"ms.contour.scope.PlayerActivity").putExtra("url",uri).putExtra("source_url",uri).putExtra("name","RTSP · $ip").putExtra("details","RTSP · системный маршрут")
                else Intent.createChooser(Intent(Intent.ACTION_VIEW,android.net.Uri.parse(uri)).addCategory(Intent.CATEGORY_BROWSABLE),"Открыть RTSP")
            activity.startActivity(intent);true
        }.getOrDefault(false)
    }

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
        closeLiveDevice()
        discoveryGeneration++
        discoveryOwner?.cancel(); discoveryOwner = null; discoveryTarget = null
        task?.cancel(); discoveryJob?.cancel()
        ScanService.unregister(observer)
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
