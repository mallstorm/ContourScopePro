package ms.contour.scope.wifi

import android.app.Application
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.net.wifi.ScanResult
import android.net.wifi.WifiManager
import android.os.Build
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

class WifiNetwork(val ssid: String, val bssid: String, val level: Int, val frequency: Int, val channel: Int,
                   val band: String, val security: String, val open: Boolean, val isMine: Boolean, val width: String = "", val measured: Long = 0, val center0: Int = 0, val center1: Int = 0, val standard: String = "")

/** Сканирование и диагностика Wi-Fi: сети рядом, занятость каналов, своя сеть, сигнал по комнатам. */
class WifiViewModel(app: Application) : AndroidViewModel(app) {
    private val context: Context get() = getApplication()
    private val manager get() = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager

    var hasPermission by mutableStateOf(false)
    var scanning by mutableStateOf(false)
    var networks by mutableStateOf<List<WifiNetwork>>(emptyList())
    var connectedSsid by mutableStateOf("")
    var liveRssi by mutableStateOf<Int?>(null)
    var meterOn by mutableStateOf(false)
    var meterHistory by mutableStateOf<List<Pair<Long,Int>>>(emptyList())
        private set
    private var meterJob: Job? = null
    private var meterBssid: String? = null
    private var meterSamples:List<WifiRoomSamples.Sample> = emptyList()
    var meterIdentity by mutableStateOf("");private set
    internal var roomHistory by mutableStateOf<List<WifiRoomSamples.Measurement>>(emptyList());private set
    var roomNote by mutableStateOf("");private set
    var roomSaving by mutableStateOf(false);private set

    init { viewModelScope.launch { roomHistory=withContext(Dispatchers.IO){WifiRoomStore.read(context)} } }
    var lastScanNote by mutableStateOf("")

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context?, intent: Intent?) { readResults() }
    }

    private var registered = false

    /** Безопасно вызывать повторно (из init и из ON_RESUME): приёмник регистрируется один раз. */
    fun start() {
        if (!registered) {
            registered = try { context.registerReceiver(receiver, IntentFilter(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION)); true } catch (e: Exception) { false }
        }
        readResults()
    }

    fun stop() {
        if (registered) { try { context.unregisterReceiver(receiver) } catch (e: Exception) { }; registered = false }
    }

    override fun onCleared() { stop(); stopMeter() }

    private fun permissionGranted(): Boolean =
        context.checkSelfPermission(android.Manifest.permission.ACCESS_FINE_LOCATION) == android.content.pm.PackageManager.PERMISSION_GRANTED || (Build.VERSION.SDK_INT < 29 &&
        context.checkSelfPermission(android.Manifest.permission.ACCESS_COARSE_LOCATION) == android.content.pm.PackageManager.PERMISSION_GRANTED)

    fun scan() {
        if (scanning) return
        scanning = true; lastScanNote = ""
        @Suppress("DEPRECATION")
        val started = try { manager.startScan() } catch (e: Exception) { false }
        if (!started) { lastScanNote = "Система ограничила частые сканирования — показаны последние известные сети."; readResults() }
        viewModelScope.launch { delay(4000); if (scanning) { scanning = false; readResults() } }
    }

    private fun readResults() {
        scanning = false
        connectedSsid = try {
            @Suppress("DEPRECATION")
            manager.connectionInfo?.ssid?.trim('"') ?: ""
        } catch (e: Exception) { "" }
        val connectedBssid = try {
            @Suppress("DEPRECATION")
            manager.connectionInfo?.bssid ?: ""
        } catch (e: Exception) { "" }
        val results: List<ScanResult> = try { manager.scanResults ?: emptyList() } catch (e: SecurityException) { hasPermission = false; emptyList() }
        hasPermission = permissionGranted()
        if (!hasPermission) connectedSsid = ""
        networks = results.map { r ->
            val ssid = try { r.SSID ?: "" } catch (e: Exception) { "" }
            val cap = r.capabilities ?: ""
            val open = !cap.contains("OWE") && !cap.contains("WAPI") && !cap.contains("WPA") && !cap.contains("WEP") && !cap.contains("EAP") && !cap.contains("SAE")
            val security = when {
                cap.contains("OWE") -> "Enhanced Open (OWE)"
                cap.contains("WAPI") -> "WAPI"
                cap.contains("SAE") -> "WPA3"
                cap.contains("WPA3") -> "WPA3"
                cap.contains("WPA2") -> "WPA2"
                cap.contains("WPA") -> "WPA"
                cap.contains("WEP") -> "WEP (устаревшая)"
                open -> "Открытая"
                else -> "—"
            }
            val freq = r.frequency
            val (channel, band) = channelOf(freq)
            WifiNetwork(ssid.ifBlank { "(скрыта)" }, r.BSSID ?: "", r.level, freq, channel, band, security, open, r.BSSID == connectedBssid,
                when(r.channelWidth) {0->"20";1->"40";2->"80";3->"160";4->"80+80";5->"320";else->"—"},
                if(r.timestamp>0) System.currentTimeMillis()-(android.os.SystemClock.elapsedRealtime()-r.timestamp/1000) else 0L,
                r.centerFreq0, r.centerFreq1,
                if (Build.VERSION.SDK_INT >= 30) when (r.wifiStandard) {
                    ScanResult.WIFI_STANDARD_11N -> "Wi-Fi 4"; ScanResult.WIFI_STANDARD_11AC -> "Wi-Fi 5"
                    ScanResult.WIFI_STANDARD_11AX -> "Wi-Fi 6/6E"; ScanResult.WIFI_STANDARD_11BE -> "Wi-Fi 7"
                    ScanResult.WIFI_STANDARD_LEGACY -> "Legacy"; else -> ""
                } else "")
        }.sortedByDescending { it.level }
    }

    private fun channelOf(freq: Int): Pair<Int, String> = when {
        freq == 2484 -> 14 to "2.4 ГГц"
        freq == 5935 -> 2 to "6 ГГц"
        freq in 2412..2472 -> ((freq - 2412) / 5 + 1) to "2.4 ГГц"
        freq in 5160..5885 -> ((freq - 5000) / 5) to "5 ГГц"
        freq in 5955..7115 -> ((freq - 5950) / 5) to "6 ГГц"
        else -> 0 to "?"
    }

    /** Overlap of actual channel bandwidth in the same band, not channel-number proximity. */
    fun crowding(own: WifiNetwork): Int = networks.count { WifiSpectrum.overlaps(own, it) }

    fun myNetwork(): WifiNetwork? = networks.firstOrNull { it.isMine }

    // ---------- живой сигнал для обхода по комнатам ----------
    fun startMeter() {
        if (meterOn) return
        meterOn = true;meterSamples=emptyList();meterHistory=emptyList();meterBssid=null;meterIdentity=""
        meterJob = viewModelScope.launch {
            while (isActive && meterOn) {
                @Suppress("DEPRECATION")
                val info=runCatching{manager.connectionInfo}.getOrNull()
                val bssid=info?.bssid
                val identity=bssid?.let(WifiRoomSamples::fingerprint).orEmpty()
                val connected=permissionGranted() && manager.isWifiEnabled && info!=null && info.networkId>=0 && identity.isNotBlank()
                if(bssid!=meterBssid || !connected){meterHistory=emptyList();meterSamples=emptyList();meterBssid=bssid}
                meterIdentity=if(connected)identity else ""
                liveRssi=if(connected)info?.rssi?.takeIf{it in -126..-1} else null
                liveRssi?.let {
                    meterHistory=(meterHistory+(System.currentTimeMillis() to it)).takeLast(90)
                    meterSamples=(meterSamples+WifiRoomSamples.Sample(identity,it,android.os.SystemClock.elapsedRealtime())).takeLast(20)
                }
                delay(1200)
            }
        }
    }
    fun saveRoom(label:String) {
        if(roomSaving||!meterOn)return
        val measurement=WifiRoomSamples.capture(label,meterIdentity,meterSamples,android.os.SystemClock.elapsedRealtime(),System.currentTimeMillis())
        if(measurement==null){roomNote="Введите комнату и дождитесь хотя бы трёх свежих показаний одной точки Wi-Fi.";return}
        roomSaving=true
        viewModelScope.launch {
            try{roomHistory=withContext(Dispatchers.IO){WifiRoomStore.add(context,measurement)};roomNote="Замер сохранён: ${measurement.median} dBm"}
            catch(e:kotlinx.coroutines.CancellationException){throw e}
            catch(_:Exception){roomNote="Не удалось сохранить замер"}
            finally{roomSaving=false}
        }
    }
    fun stopMeter() { meterJob?.cancel(); meterJob = null; meterOn = false; liveRssi = null;meterSamples=emptyList();meterIdentity="" }

    companion object {
        fun quality(rssi: Int): String = when {
            rssi >= -55 -> "Отличный"
            rssi >= -67 -> "Хороший"
            rssi >= -75 -> "Слабый"
            else -> "Очень слабый"
        }
    }
}
