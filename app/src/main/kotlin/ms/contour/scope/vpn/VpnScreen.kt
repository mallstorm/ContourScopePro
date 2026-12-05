@file:OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)

package ms.contour.scope.vpn

import ms.contour.scope.design.BigField
import ms.contour.scope.design.Dot
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.ErrorCard
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.InfoRow
import ms.contour.scope.design.LoadingCard
import ms.contour.scope.design.MonoBlock
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SectionTitle
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.TextDialog
import ms.contour.scope.design.copyText
import ms.contour.scope.design.open
import ms.contour.scope.design.shareText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import android.app.Activity
import android.app.Application
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.net.VpnService
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.HostsActivity
import ms.contour.scope.HostsEntry
import ms.contour.scope.HostsParser
import ms.contour.scope.HostsStore
import ms.contour.scope.HostsVpnService
import ms.contour.scope.VpnDiagnostics
import ms.contour.scope.VpnNetworkCoordinator
import ms.contour.scope.VpnStateRecovery
import ms.contour.scope.XrayProfilePreflight
import ms.contour.scope.XrayProfileStore
import java.io.File

/** Режим, который выбирает человек: только свои адреса, через сервер или без сервера (для записи трафика). */
enum class VpnMode(val title: String, val text: String) {
    HOSTS("Свои адреса", "Подменяет адреса выбранных сайтов. Остальной трафик идёт как обычно."),
    SERVER("Через сервер", "Трафик выбранного профиля идёт через ваш сервер. Свои адреса и DNS действуют внутри туннеля."),
    SINGBOX("sing-box", "Hysteria2, TUIC, WireGuard, OpenVPN и AnyTLS через проверенный ключ из раздела «Ключи»."),
    LOCAL("Без сервера", "Трафик идёт без внешнего сервера. Можно применять свои адреса и DNS.")
}

private fun bytesText(v: Long): String = when {
    v >= 1L shl 30 -> String.format(java.util.Locale.US, "%.1f ГБ", v / 1073741824.0)
    v >= 1L shl 20 -> String.format(java.util.Locale.US, "%.1f МБ", v / 1048576.0)
    v >= 1024 -> "${v / 1024} КБ"
    else -> "$v Б"
}

class VpnViewModel(app: Application) : AndroidViewModel(app) {
    private val context: Context get() = getApplication()
    private val state get() = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
    private val hosts by lazy { HostsStore(context) }
    private val servers by lazy { XrayProfileStore(context) }

    // состояние службы
    var lifecycle by mutableStateOf(HostsVpnService.STATE_OFF); private set
    var runningMode by mutableStateOf(""); private set
    var message by mutableStateOf(""); private set
    var runningProfile by mutableStateOf(""); private set
    var runningProfileId by mutableStateOf(""); private set
    var capturing by mutableStateOf(false); private set
    var appliedNote by mutableStateOf("")

    // выбор и данные
    var mode by mutableStateOf(VpnMode.HOSTS)
    var serverList by mutableStateOf<List<XrayProfileStore.Info>>(emptyList()); private set
    var selectedServer by mutableStateOf(""); private set
    var hostProfiles by mutableStateOf<List<HostsStore.Profile>>(emptyList()); private set
    var entries by mutableStateOf<List<HostsEntry>>(emptyList()); private set
    var dnsServers by mutableStateOf("")
    var basicUpstream by mutableStateOf("")
    var appThroughTunnel by mutableStateOf(true)

    // запись
    var filter by mutableStateOf("")
    var seen by mutableStateOf(0L); private set
    var written by mutableStateOf(0L); private set
    var writtenBytes by mutableStateOf(0L); private set
    var flows by mutableStateOf<List<Flow>>(emptyList()); private set
    var files by mutableStateOf<List<File>>(emptyList()); private set
    var finishing by mutableStateOf(false); private set
    var mitm by mutableStateOf(false); private set
    var blockQuic by mutableStateOf(true); private set
    var targets by mutableStateOf<Set<String>>(emptySet()); private set
    var targetsExcluded by mutableStateOf(false); private set
    var caInstalled by mutableStateOf(false); private set
    var caNote by mutableStateOf(""); private set
    var caFingerprint by mutableStateOf(""); private set
    var apps by mutableStateOf<List<Pair<String, String>>>(emptyList()); private set

    val active: Boolean get() = lifecycle == HostsVpnService.STATE_ACTIVE
    val busy: Boolean get() = lifecycle == HostsVpnService.STATE_STARTING || lifecycle == HostsVpnService.STATE_STOPPING
    val serverActive: Boolean get() = active && runningMode == HostsVpnService.MODE_XRAY && runningProfileId.isNotEmpty()
    val singBoxActive: Boolean get() = active && runningMode == HostsVpnService.MODE_SINGBOX
    private val captureDir get() = File(context.filesDir, "captures")

    init {
        viewModelScope.launch(Dispatchers.IO) {
            try { ms.contour.scope.vpn.session.VpnSessionManager.recover(context) } catch (e: Throwable) { }
            dnsServers = VpnSettings.dnsServers(context).joinToString(", "); basicUpstream = VpnSettings.basicUpstream(context)
            appThroughTunnel = VpnSettings.appThroughTunnel(context)
            mitm = VpnSettings.mitm(context); blockQuic = VpnSettings.blockQuic(context); targets = VpnSettings.targetApps(context); targetsExcluded = VpnSettings.targetsExcluded(context)
            if (mitm) caInstalled = Mitm.caInstalled(context)
            val desired = state.getString("desiredMode", HostsVpnService.MODE_BASIC)
            mode = when (desired) {
                HostsVpnService.MODE_XRAY -> if (VpnSettings.directMode(context)) VpnMode.LOCAL else VpnMode.SERVER
                HostsVpnService.MODE_SINGBOX -> VpnMode.SINGBOX
                else -> VpnMode.HOSTS
            }
            reloadData()
        }
        viewModelScope.launch {
            while (isActive) { poll(); delay(1000) }
        }
        viewModelScope.launch { watchFailover() }
    }

    private suspend fun poll() = withContext(Dispatchers.IO) {
        try { ms.contour.scope.vpn.session.VpnSessionManager.recover(context) } catch (e: Throwable) { }
        val p = state
        lifecycle = p.getString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_OFF) ?: HostsVpnService.STATE_OFF
        runningMode = p.getString("mode", "") ?: ""; message = p.getString("message", "") ?: ""
        runningProfile = p.getString("profile", "") ?: ""; runningProfileId = p.getString("profileId", "") ?: ""
        val session = CaptureHub.session
        capturing = session != null && lifecycle == HostsVpnService.STATE_ACTIVE
        if (session != null) { seen = session.seen; written = session.written; writtenBytes = session.writtenBytes; flows = session.topFlows(25); session.flush() }
        files = CaptureHub.files(captureDir); finishing = CaptureHub.converting
    }

    private fun reloadData() {
        try {
            serverList = servers.profiles(); selectedServer = servers.info().id
            hostProfiles = hosts.profiles()
            val current = hosts.activeProfile()
            entries = if (current == null) emptyList() else hosts.entries(current.id)
        } catch (e: Exception) { }
    }

    private fun io(block: () -> Unit) = viewModelScope.launch(Dispatchers.IO) { try { block() } catch (e: Exception) { appliedNote = e.message ?: "Не получилось" }; reloadData() }

    // ---------- включение и выключение ----------
    fun start() {
        val service = when (mode) { VpnMode.HOSTS -> HostsVpnService.MODE_BASIC; VpnMode.SINGBOX -> HostsVpnService.MODE_SINGBOX; else -> HostsVpnService.MODE_XRAY }
        try { XrayProfilePreflight.cancel() } catch (e: Throwable) { }
        try { ms.contour.scope.vpn.session.VpnSessionManager.startHosts(context, service, direct = mode == VpnMode.LOCAL) }
        catch (e: Exception) { appliedNote = e.message ?: "VPN не запущен" }

    }

    fun stop() {
        try { ms.contour.scope.vpn.session.VpnSessionManager.stopHosts(context) }
        catch (e: Exception) { appliedNote = e.message ?: "Не удалось остановить VPN" }

    }

    /** Применяет изменённые адреса и DNS к работающему VPN, не разрывая его. */
    fun applyLive() {
        if (!active) { appliedNote = "Сохранено. Начнёт действовать при включении."; return }
        ms.contour.scope.vpn.session.VpnSessionManager.reloadHosts(context)
        appliedNote = if (runningMode == HostsVpnService.MODE_SINGBOX) "sing-box переподключается для применения изменений" else "Применено на лету, VPN не прерывался."
    }

    // ---------- серверы ----------
    fun addServer(raw: String, done: (String?) -> Unit) = viewModelScope.launch {
        val error = withContext(Dispatchers.IO) { try { servers.add(raw.trim()); null } catch (e: Exception) { e.message ?: "Ссылка не распознана" } }
        withContext(Dispatchers.IO) { reloadData() }; done(error)
    }
    fun refreshServers() = io { }

    fun prepareServerConnection(id: String, done: (Boolean) -> Unit) = viewModelScope.launch {
        val selected = withContext(Dispatchers.IO) {
            runCatching { servers.select(id); reloadData() }.isSuccess
        }
        if (selected) mode = VpnMode.SERVER
        else appliedNote = "Сервер недоступен"
        done(selected)
    }

    fun selectServer(id: String) = io { servers.select(id); if (serverActive && runningProfileId != id) { reloadData(); viewModelScope.launch { mode = VpnMode.SERVER; start() } } }
    fun renameServer(id: String, name: String) = io { servers.rename(id, name.trim()) }
    fun deleteServer(id: String) = io { servers.delete(id) }

    // ---------- свои адреса ----------
    fun saveEntry(existing: HostsEntry?, address: String, names: String, comment: String): String? {
        val ip = HostsParser.normalizeAddress(address) ?: return "Адрес должен быть IP: например 203.0.113.10"
        val list = names.split(' ', ',', '\n', '\t').map { it.trim() }.filter { it.isNotEmpty() }.map { HostsParser.normalizeHostname(it) ?: return "Не похоже на имя сайта: $it" }
        if (list.isEmpty()) return "Укажите хотя бы одно имя сайта"
        io {
            val profile = hosts.activeProfile() ?: return@io
            val e = existing ?: HostsEntry()
            e.profileId = profile.id; e.address = ip; e.hostnames.clear(); e.hostnames.addAll(list); e.comment = comment.trim()
            hosts.saveEntry(e); applyLive()
        }
        return null
    }
    fun toggleEntry(e: HostsEntry, enabled: Boolean) = io { e.enabled = enabled; hosts.saveEntry(e); applyLive() }
    fun deleteEntry(e: HostsEntry) = io { hosts.deleteEntry(e.id, e.profileId); applyLive() }
    fun importText(raw: String, replace: Boolean, done: (String) -> Unit) = viewModelScope.launch {
        val text = withContext(Dispatchers.IO) {
            try {
                val profile = hosts.activeProfile() ?: return@withContext "Нет набора адресов"
                val parsed = HostsParser.parse(raw, profile.id)
                if (parsed.entries.isEmpty()) return@withContext "В тексте не найдено строк вида «IP имя»"
                val merged = if (replace) parsed.entries else hosts.entries(profile.id) + parsed.entries
                hosts.replaceEntries(profile.id, merged); reloadData(); applyLive()
                "Добавлено строк: ${parsed.entries.size}" + (if (parsed.issues.isNotEmpty()) " · пропущено с ошибками: ${parsed.issues.count { it.error }}" else "")
            } catch (e: Exception) { e.message ?: "Не получилось" }
        }
        done(text)
    }
    fun exportText(): String = entries.joinToString("\n") { it.canonicalLine() }
    fun activateProfile(id: String) = io { hosts.activate(id); reloadData(); applyLive() }
    fun createProfile(name: String) = io { val p = hosts.createProfile(name); hosts.activate(p.id) }
    fun deleteProfile(id: String) = io { hosts.deleteProfile(id); hosts.activeProfile() ?: hosts.profiles().firstOrNull()?.let { hosts.activate(it.id) }; applyLive() }

    // ---------- DNS ----------
    fun saveDns() {
        VpnSettings.setDnsServers(context, dnsServers); VpnSettings.setBasicUpstream(context, basicUpstream); VpnSettings.setAppThroughTunnel(context, appThroughTunnel)
        applyLive()
    }

    // ---------- расшифровка и выбор приложений ----------
    fun switchMitm(on: Boolean) = viewModelScope.launch(Dispatchers.IO) {
        if (on) try { Mitm.ensureCa(context) } catch (e: Exception) { appliedNote = "Не удалось создать сертификат"; return@launch }
        VpnSettings.setMitm(context, on); mitm = on
        caInstalled = on && Mitm.caInstalled(context)
        if (active && runningMode == HostsVpnService.MODE_XRAY) applyLive()
    }
    fun switchQuic(on: Boolean) { VpnSettings.setBlockQuic(context, on); blockQuic = on; if (mitm && active && runningMode == HostsVpnService.MODE_XRAY) applyLive() }
    fun refreshCa() = viewModelScope.launch(Dispatchers.IO) {
        val d = Mitm.diagnose(context)
        caInstalled = VpnSettings.mitm(context) && d.installed; caFingerprint = d.shortFingerprint
    }

    /** Кнопка «Я установил — проверить»: говорит, что именно найдено и почему сертификат не засчитан. */
    fun checkCa(done: (String) -> Unit) = viewModelScope.launch {
        val d = withContext(Dispatchers.IO) { Mitm.diagnose(context) }
        caInstalled = d.installed; caFingerprint = d.shortFingerprint
        caNote = when {
            d.installed -> ""
            d.error.isNotEmpty() -> "Не удалось прочитать список сертификатов: " + d.error
            d.staleSameName -> "В системе есть другой сертификат «Контур» — от прошлой установки. Удалите его (Настройки → Шифрование и учётные данные → Пользовательские сертификаты) и установите свежий файл contour-ca-${d.shortFingerprint}.crt."
            else -> "Нашего сертификата среди пользовательских ЦС нет (пользовательских: ${d.userCount}). Проверьте: выбран пункт «Сертификат ЦС», а не «VPN и приложения»; установка закончилась без ошибки (нужна блокировка экрана); выбран именно файл contour-ca-${d.shortFingerprint}.crt. Отпечаток: ${d.fingerprint.take(16)}…"
        }
        done(if (d.installed) "Сертификат «Контур» установлен" else "Сертификат не найден")
    }
    fun exportCa(target: Uri, done: (Boolean) -> Unit) = viewModelScope.launch {
        val ok = withContext(Dispatchers.IO) { try { val file = Mitm.ensureCa(context); context.contentResolver.openOutputStream(target)?.use { it.write(file.readBytes()) }; true } catch (e: Exception) { false } }
        done(ok)
    }
    fun loadApps() = viewModelScope.launch(Dispatchers.IO) {
        if (apps.isNotEmpty()) return@launch
        val pm = context.packageManager
        apps = try {
            pm.queryIntentActivities(Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)
                .map { it.activityInfo.packageName to (it.loadLabel(pm)?.toString() ?: it.activityInfo.packageName) }
                .filter { it.first != context.packageName }.distinctBy { it.first }.sortedBy { it.second.lowercase() }
        } catch (e: Exception) { emptyList() }
    }
    /** Список приложений действует на уровне VPN, поэтому при включённом VPN он переподключается. */
    fun chooseTargets(value: Set<String>, excluded: Boolean = targetsExcluded) {
        VpnSettings.setTargetApps(context, value); targets = value
        VpnSettings.setTargetsExcluded(context, excluded); targetsExcluded = excluded
        if (active && runningMode == HostsVpnService.MODE_XRAY) {
            mode = if (runningProfileId.isBlank()) VpnMode.LOCAL else VpnMode.SERVER
            appliedNote = "VPN переподключается для выбранных приложений."
            start()
        }
    }
    fun appLabel(pkg: String): String = apps.firstOrNull { it.first == pkg }?.second ?: pkg

    // ---------- запись ----------
    fun startCapture() { ms.contour.scope.vpn.session.VpnSessionManager.hostsCommand(context, HostsVpnService.ACTION_CAPTURE_START, filter.trim()); seen = 0; written = 0; writtenBytes = 0; flows = emptyList() }
    fun stopCapture() { ms.contour.scope.vpn.session.VpnSessionManager.hostsCommand(context, HostsVpnService.ACTION_CAPTURE_STOP) }
    fun deleteFile(file: File) { try { file.delete() } catch (e: Exception) { }; files = CaptureHub.files(captureDir) }
    fun copyFile(file: File, target: Uri, done: (Boolean) -> Unit) = viewModelScope.launch {
        val ok = withContext(Dispatchers.IO) { try { context.contentResolver.openOutputStream(target)?.use { out -> file.inputStream().use { it.copyTo(out) } }; true } catch (e: Exception) { false } }
        done(ok)
    }

    // ---------- доменная маршрутизация (напрямую / через тоннель) ----------
    var splitRules by mutableStateOf<List<Pair<String, Boolean>>>(emptyList()); private set

    fun loadSplitRules() { splitRules = VpnSettings.splitRules(context) }
    fun addSplitRule(domain: String, direct: Boolean) {
        val clean = domain.trim().removePrefix("http://").removePrefix("https://").substringBefore('/')
        if (clean.isEmpty()) return
        val next = splitRules.filter { !it.first.equals(clean, true) } + (clean to direct)
        VpnSettings.setSplitRules(context, next); splitRules = next; applyLive()
    }
    fun removeSplitRule(domain: String) {
        val next = splitRules.filter { !it.first.equals(domain, true) }
        VpnSettings.setSplitRules(context, next); splitRules = next; applyLive()
    }

    // ---------- блокировка и подсветка по хосту ----------
    var blockedHosts by mutableStateOf<List<String>>(emptyList()); private set
    var highlightedHosts by mutableStateOf<List<String>>(emptyList()); private set

    fun loadHostRules() { blockedHosts = VpnSettings.blockedHosts(context); highlightedHosts = VpnSettings.highlightedHosts(context) }
    private fun cleanHost(host: String) = host.trim().removePrefix("http://").removePrefix("https://").substringBefore('/').lowercase()

    fun addBlockedHost(host: String) {
        val clean = cleanHost(host); if (clean.isEmpty()) return
        val next = (blockedHosts.filter { !it.equals(clean, true) } + clean)
        VpnSettings.setBlockedHosts(context, next); blockedHosts = next; applyLive()
    }
    fun removeBlockedHost(host: String) {
        val next = blockedHosts.filter { !it.equals(host, true) }
        VpnSettings.setBlockedHosts(context, next); blockedHosts = next; applyLive()
    }
    fun addHighlightedHost(host: String) {
        val clean = cleanHost(host); if (clean.isEmpty()) return
        val next = (highlightedHosts.filter { !it.equals(clean, true) } + clean)
        VpnSettings.setHighlightedHosts(context, next); highlightedHosts = next
    }
    fun removeHighlightedHost(host: String) {
        val next = highlightedHosts.filter { !it.equals(host, true) }
        VpnSettings.setHighlightedHosts(context, next); highlightedHosts = next
    }

    // ---------- экспорт соединений журнала ----------
    fun exportFlowsJson(): String {
        val array = org.json.JSONArray()
        for (f in flows) array.put(org.json.JSONObject()
            .put("host", f.host).put("remote", f.remote).put("port", f.port).put("protocol", f.protocol)
            .put("packets", f.packets).put("sentBytes", f.sent).put("receivedBytes", f.received).put("lastAt", f.lastAt)
            .put("highlighted", highlightedHosts.any { h -> f.host.equals(h, true) || f.host.endsWith(".$h", true) || f.remote == h }))
        return org.json.JSONObject().put("capturedAt", System.currentTimeMillis()).put("flows", array).toString(2)
    }

    // ---------- резервный сервер и автопереключение ----------
    private val failoverPrefs get() = context.getSharedPreferences("vpn_failover", Context.MODE_PRIVATE)
    var reserveServer by mutableStateOf(failoverPrefs.getString("reserve", "") ?: ""); private set
    var autoFailover by mutableStateOf(failoverPrefs.getBoolean("auto", false)); private set
    var failoverNote by mutableStateOf(""); private set
    private var failoverSwitches = 0
    private var errorSince = 0L

    fun setReserve(id: String) {
        reserveServer = if (reserveServer == id) "" else id
        failoverPrefs.edit().putString("reserve", reserveServer).apply()
    }

    fun enableAutoFailover(on: Boolean) { autoFailover = on; failoverPrefs.edit().putBoolean("auto", on).apply() }

    /** Если подключение через сервер закончилось ошибкой, включает резервный сервер; не больше двух переключений за серию ошибок. */
    private suspend fun watchFailover() {
        while (viewModelScope.isActive) {
            delay(3000)
            if (lifecycle == HostsVpnService.STATE_ACTIVE) { failoverSwitches = 0; errorSince = 0; continue }
            if (lifecycle != HostsVpnService.STATE_ERROR || !autoFailover || mode != VpnMode.SERVER) { errorSince = 0; continue }
            if (errorSince == 0L) errorSince = System.currentTimeMillis()
            if (System.currentTimeMillis() - errorSince < 4000 || failoverSwitches >= 2) continue
            val reserve = serverList.firstOrNull { it.id == reserveServer && it.id != selectedServer } ?: continue
            val failed = serverList.firstOrNull { it.id == selectedServer }
            failoverSwitches++; errorSince = 0
            withContext(Dispatchers.IO) { servers.select(reserve.id); reloadData() }
            reserveServer = failed?.id ?: ""
            failoverPrefs.edit().putString("reserve", reserveServer).apply()
            failoverNote = "Сервер «${failed?.name?.ifEmpty { failed.endpoint } ?: "—"}» не подключился — включён резервный «${reserve.name.ifEmpty { reserve.endpoint }}»"
            mode = VpnMode.SERVER; start()
        }
    }

    // ---------- скорость серверов ----------
    var serverPings by mutableStateOf<Map<String, Long>>(emptyMap()); private set
    var pingingServers by mutableStateOf(false); private set

    fun pingServers() {
        if (pingingServers) return
        pingingServers = true
        viewModelScope.launch(Dispatchers.IO) {
            val results = HashMap<String, Long>()
            for (info in serverList) {
                val target = info.endpoint
                val host = target.substringBeforeLast(':', target)
                val port = target.substringAfterLast(':', "").toIntOrNull() ?: 443
                if (host.isEmpty()) { results[info.id] = -1; continue }
                results[info.id] = try {
                    val t0 = System.nanoTime()
                    java.net.Socket().use { it.connect(java.net.InetSocketAddress(host, port), 3500) }
                    (System.nanoTime() - t0) / 1_000_000
                } catch (e: Exception) { -1 }
            }
            serverPings = results; pingingServers = false
        }
    }

    /** Выбирает и, если VPN уже работает через сервер, переключается на самый быстрый из опрошенных. */
    fun switchToFastest() {
        val best = serverPings.filterValues { it >= 0 }.minByOrNull { it.value } ?: return
        if (best.key == selectedServer && serverActive) return
        selectServer(best.key)
    }
}

/** Shared DNS/Hosts editors for cards. No connection controls or alternate profile. */
@Composable
internal fun CardNetworkSettings(page: Int, vm: VpnViewModel = viewModel()) {
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp).verticalScroll(rememberScrollState()).padding(bottom = 12.dp)) {
        Spacer(Modifier.height(8.dp))
        when (page) {
            0 -> HostsTab(vm)
            2 -> DnsTab(vm)
        }
    }
}

@Composable
private fun HostsTab(vm: VpnViewModel) {
    val context = LocalContext.current
    var editing by remember { mutableStateOf<HostsEntry?>(null) }
    var adding by remember { mutableStateOf(false) }
    var importing by remember { mutableStateOf(false) }
    var newProfile by remember { mutableStateOf(false) }
    val active = vm.hostProfiles.firstOrNull { it.active }

    SectionTitle("Свои адреса сайтов", action = "Вставить списком", onAction = { importing = true })
    Text("Здесь вы сами решаете, на какой адрес ведёт имя сайта — как в файле hosts. Изменения применяются сразу, даже при включённом VPN.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    if (vm.hostProfiles.size > 1 || active?.id != HostsStore.DEFAULT_PROFILE_ID) FlowRow(Modifier.padding(top = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        vm.hostProfiles.forEach { p -> FilterChip(selected = p.active, onClick = { if (!p.active) vm.activateProfile(p.id) }, label = { Text(p.name) }) }
    }
    Spacer(Modifier.height(8.dp))
    if (vm.entries.isEmpty()) SoftCard { Text("Пока нет ни одного правила.", style = MaterialTheme.typography.bodyMedium) }
    else SoftCard(padding = 8.dp) {
        vm.entries.forEach { e ->
            Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).clickable { editing = e }.padding(horizontal = 8.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(e.hostnames.joinToString(", "), style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    Text("→ " + e.address + (if (e.comment.isNotEmpty()) "  · " + e.comment else ""), style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace,
                        color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Switch(checked = e.enabled, onCheckedChange = { vm.toggleEntry(e, it) })
            }
        }
    }
    Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = { adding = true }, modifier = Modifier.weight(1f)) { Icon(Icons.Rounded.Add, null); Spacer(Modifier.width(6.dp)); Text("Добавить правило") }
        if (vm.entries.isNotEmpty()) OutlinedButton(onClick = { copyText(context, vm.exportText(), "Список скопирован") }) { Text("Копировать") }
    }
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        TextButton(onClick = { newProfile = true }) { Text("Новый набор") }
        if (active != null && active.id != HostsStore.DEFAULT_PROFILE_ID) TextButton(onClick = { vm.deleteProfile(active.id) }, colors = ButtonDefaults.textButtonColors(contentColor = tones.bad)) { Text("Удалить набор") }
        Spacer(Modifier.weight(1f))
        TextButton(onClick = { open(context, HostsActivity::class.java) }) { Text("Системный hosts (root)") }
    }

    if (adding || editing != null) EntrySheet(vm, editing) { adding = false; editing = null }
    if (newProfile) TextDialog("Новый набор адресов", "", "Например: тестовый сервер", onClose = { newProfile = false }) { vm.createProfile(it); newProfile = false }
    if (importing) {
        var raw by remember { mutableStateOf("") }
        ModalBottomSheet(onDismissRequest = { importing = false }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 28.dp).verticalScroll(rememberScrollState())) {
                Text("Вставить списком", style = MaterialTheme.typography.titleLarge)
                Text("По одной строке на правило: сначала IP, потом имена сайтов.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.height(8.dp))
                BigField(raw, { raw = it }, "203.0.113.10 example.com www.example.com", singleLine = false, minLines = 5, mono = true, keyboard = KeyboardType.Text)
                Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(onClick = { vm.importText(raw, false) { toast(context, it) }; importing = false }, enabled = raw.isNotBlank(), modifier = Modifier.weight(1f)) { Text("Добавить") }
                    OutlinedButton(onClick = { vm.importText(raw, true) { toast(context, it) }; importing = false }, enabled = raw.isNotBlank()) { Text("Заменить всё") }
                }
            }
        }
    }
}

@Composable
private fun EntrySheet(vm: VpnViewModel, existing: HostsEntry?, onClose: () -> Unit) {
    val context = LocalContext.current
    var address by remember { mutableStateOf(existing?.address ?: "") }
    var names by remember { mutableStateOf(existing?.hostnames?.joinToString(" ") ?: "") }
    var comment by remember { mutableStateOf(existing?.comment ?: "") }
    ModalBottomSheet(onDismissRequest = onClose) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 28.dp).verticalScroll(rememberScrollState())) {
            Text(if (existing == null) "Новое правило" else "Правило", style = MaterialTheme.typography.titleLarge)
            Spacer(Modifier.height(10.dp))
            BigField(names, { names = it }, "Сайт: example.com www.example.com", leading = Icons.Rounded.Language)
            Spacer(Modifier.height(8.dp))
            BigField(address, { address = it }, "Куда вести: IP-адрес", leading = Icons.Rounded.Dns, keyboard = KeyboardType.Ascii, mono = true)
            Spacer(Modifier.height(8.dp))
            BigField(comment, { comment = it }, "Заметка (необязательно)", leading = Icons.Rounded.Notes, keyboard = KeyboardType.Text)
            Button(onClick = { val error = vm.saveEntry(existing, address, names, comment); if (error == null) onClose() else toast(context, error) }, modifier = Modifier.fillMaxWidth().padding(top = 12.dp)) { Text("Сохранить и применить") }
            if (existing != null) TextButton(onClick = { vm.deleteEntry(existing); onClose() }, modifier = Modifier.fillMaxWidth(), colors = ButtonDefaults.textButtonColors(contentColor = tones.bad)) { Text("Удалить правило") }
        }
    }
}

// ------------------------------------------------------------------ Серверы

@Composable
private fun DnsTab(vm: VpnViewModel) {
    val scope = rememberCoroutineScope()
    val presets = listOf("Cloudflare" to "1.1.1.1", "Google" to "8.8.8.8", "Quad9" to "9.9.9.9", "AdGuard" to "94.140.14.14", "Яндекс" to "77.88.8.8", "Cloudflare DoH" to "https://1.1.1.1/dns-query")
    SectionTitle("DNS-серверы")
    SoftCard {
        Text("Внутри туннеля", style = MaterialTheme.typography.titleSmall)
        Text("Кто отвечает на вопрос «какой адрес у сайта», когда VPN включён через сервер или без сервера. Пусто — Cloudflare и Google.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.height(6.dp))
        BigField(vm.dnsServers, { vm.dnsServers = it }, "1.1.1.1, 8.8.8.8", leading = Icons.Rounded.Dns, keyboard = KeyboardType.Ascii, mono = true)
        FlowRow(Modifier.padding(top = 4.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            presets.forEach { (title, value) -> SuggestionChip(onClick = { vm.dnsServers = value }, label = { Text(title) }) }
        }
        HorizontalDivider(Modifier.padding(vertical = 10.dp), color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f))
        Text("В режиме «Свои адреса»", style = MaterialTheme.typography.titleSmall)
        Text("Куда пересылать остальные DNS-запросы. Пусто — сервер, который выдала ваша сеть.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.height(6.dp))
        BigField(vm.basicUpstream, { vm.basicUpstream = it }, "Например 1.1.1.1", leading = Icons.Rounded.Dns, keyboard = KeyboardType.Ascii, mono = true)
        Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Проверки «Контур» идут через сервер", style = MaterialTheme.typography.bodyMedium)
                Text("Анализ сайта, DNS, «Мой адрес» и ТВ работают так, будто вы находитесь там, где сервер", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Switch(checked = vm.appThroughTunnel, onCheckedChange = { vm.appThroughTunnel = it })
        }
        Button(onClick = { vm.saveDns() }, modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) { Text(if (vm.active) "Применить без разрыва VPN" else "Сохранить") }
    }

    SectionTitle("DNS-запрос")
    var name by remember { mutableStateOf("") }
    var type by remember { mutableStateOf("A") }
    var resolver by remember { mutableIntStateOf(0) }
    var through by remember { mutableStateOf(true) }
    var busy by remember { mutableStateOf(false) }
    var answer by remember { mutableStateOf<DnsTool.Answer?>(null) }
    val viaTunnel = through && vm.serverActive
    fun ask() = scope.launch {
        busy = true
        answer = withContext(Dispatchers.IO) { DnsTool.query(name, type, DnsTool.resolvers[resolver].second, viaTunnel) }
        busy = false
    }
    SoftCard {
        BigField(name, { name = it }, "Имя сайта: example.com", onGo = { if (name.isNotBlank() && !busy) ask() }, leading = Icons.Rounded.Language)
        FlowRow(Modifier.padding(top = 4.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            listOf("A", "AAAA", "CNAME", "MX", "TXT", "NS", "CAA").forEach { v -> FilterChip(selected = type == v, onClick = { type = v }, label = { Text(v) }) }
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            DnsTool.resolvers.forEachIndexed { i, r -> FilterChip(selected = resolver == i, onClick = { resolver = i }, label = { Text(r.first) }) }
        }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(if (vm.serverActive) "Спросить через сервер VPN" else "Через сервер — когда VPN включён", style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
            Switch(checked = viaTunnel, onCheckedChange = { through = it }, enabled = vm.serverActive)
        }
        Button(onClick = { ask() }, enabled = name.isNotBlank() && !busy, modifier = Modifier.fillMaxWidth().padding(top = 6.dp)) { Text(if (busy) "Спрашиваем…" else "Спросить") }
        answer?.let { a ->
            Spacer(Modifier.height(10.dp))
            if (a.error.isNotEmpty()) ErrorCard("Нет ответа (${a.via}): ${a.error}")
            else {
                Text("${a.status} · ${a.via} · ${a.millis} мс", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (a.records.isEmpty()) Text("Записей этого типа нет.", style = MaterialTheme.typography.bodyMedium)
                a.records.forEach { r -> InfoRow(r.type, r.value, mono = true) }
            }
        }
    }
}

// ------------------------------------------------------------------ Запись

@Composable
private fun LogTab(vm: VpnViewModel) {
    val context = LocalContext.current
    var log by remember { mutableStateOf("") }
    var crash by remember { mutableStateOf("") }
    val scope = rememberCoroutineScope()
    LaunchedEffect(vm.lifecycle, vm.message) {
        log = withContext(Dispatchers.IO) { VpnDiagnostics.read(context).lines().takeLast(120).joinToString("\n") }
        crash = withContext(Dispatchers.IO) { CrashLog.read(context) }
    }
    SectionTitle("Причина последнего сбоя", action = if (crash.isNotEmpty()) "Очистить" else null, onAction = { CrashLog.clear(context); crash = "" })
    if (crash.isEmpty()) Text("Сбоев не записано.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    else MonoBlock(crash.takeLast(9000))
    Row(Modifier.fillMaxWidth().padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = { shareText(context, "Contour Scope Pro · журнал VPN\n\n" + crash + "\n\n=== Журнал подключения ===\n" + log, "Журнал VPN «Контур»") }, modifier = Modifier.weight(1f)) { Icon(Icons.Rounded.Share, null, Modifier.size(18.dp)); Spacer(Modifier.width(6.dp)); Text("Отправить журнал") }
        OutlinedButton(onClick = { scope.launch { crash = withContext(Dispatchers.IO) { CrashLog.captureSystemLog(context, "снято вручную"); CrashLog.read(context) } } }) { Text("Снять сейчас") }
    }
    SectionTitle("Журнал", action = "Копировать", onAction = { copyText(context, log, "Журнал скопирован") })
    Text("Что происходило при подключении. Пароли и ключи в журнал не попадают.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(8.dp))
    MonoBlock(log.ifEmpty { "Пока пусто." })
}


@Composable
internal fun AppPicker(apps: List<Pair<String, String>>, selected: Set<String>, excluded: Boolean, onClose: () -> Unit, onDone: (Set<String>, Boolean) -> Unit) {
    var chosen by remember { mutableStateOf(selected) }
    var except by remember { mutableStateOf(excluded) }
    var query by remember { mutableStateOf("") }
    val shown = apps.filter { query.isBlank() || it.second.contains(query.trim(), true) || it.first.contains(query.trim(), true) }
        .sortedByDescending { it.first in selected }
    ModalBottomSheet(onDismissRequest = onClose) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 20.dp)) {
            Text("Для каких приложений", style = MaterialTheme.typography.titleLarge)
            Text(if (chosen.isEmpty()) "Сейчас: все приложения" else if (except) "Все приложения, кроме выбранных: ${chosen.size}" else "Только выбранные: ${chosen.size}", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                FilterChip(!except, { except = false }, { Text("VPN только для них") })
                FilterChip(except, { except = true }, { Text("VPN для всех, кроме них") })
            }
            Spacer(Modifier.height(8.dp))
            BigField(query, { query = it }, "Поиск приложения", keyboard = KeyboardType.Text)
            androidx.compose.foundation.lazy.LazyColumn(Modifier.fillMaxWidth().heightIn(max = 380.dp)) {
                items(shown.size) { index ->
                    val (pkg, label) = shown[index]
                    Row(Modifier.fillMaxWidth().clickable { chosen = if (pkg in chosen) chosen - pkg else chosen + pkg }.padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                        Checkbox(checked = pkg in chosen, onCheckedChange = { chosen = if (it) chosen + pkg else chosen - pkg })
                        Column(Modifier.weight(1f)) {
                            Text(label, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text(pkg, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            }
            Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = { chosen = emptySet() }, modifier = Modifier.weight(1f)) { Text("Все приложения") }
                Button(onClick = { onDone(chosen, except) }, modifier = Modifier.weight(1f)) { Text("Готово") }
            }
        }
    }
}
