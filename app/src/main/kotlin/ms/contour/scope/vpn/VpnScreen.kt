@file:OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)

package ms.contour.scope.vpn

import ms.contour.scope.design.ContourSheet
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
import kotlinx.coroutines.Job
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
    SINGBOX("sing-box", "Hysteria2, TUIC, WireGuard, OpenVPN (эксп.) и AnyTLS через проверенный ключ из раздела «Ключи»."),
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
    private val generalRepo by lazy { ms.contour.scope.GeneralVpnRepository(context) }
    private val generalPrefs get() = context.getSharedPreferences("contour_general_vpn_ui",Context.MODE_PRIVATE)
    var generalColumns by mutableStateOf(generalPrefs.getInt("columns",2).coerceIn(1,3)); private set
    var generalFavorites by mutableStateOf(generalPrefs.getStringSet("favorites",emptySet()).orEmpty().toSet()); private set
    var generalSources by mutableStateOf<List<GeneralVpnSource>>(emptyList()); private set
    var generalDetails by mutableStateOf<Map<String,String>>(emptyMap()); private set
    var generalLoading by mutableStateOf(false); private set
    var generalSelecting by mutableStateOf(false); private set
    @Volatile private var generalSelectionVersion = 0L
    private var generalSelectionJob: Job? = null
    @Volatile private var failoverTicket = 0L
    var generalTrafficAvailable by mutableStateOf(false); private set
    var generalBridgeTotals by mutableStateOf<Pair<Long,Long>?>(null); private set
    var generalUpRate by mutableStateOf(0L); private set
    var generalDownRate by mutableStateOf(0L); private set
    var generalConnectedForMillis by mutableStateOf(-1L); private set
    var generalControlHealth by mutableStateOf(ms.contour.scope.VpnControlHealth.NONE); private set
    val generalHealthVerified get() = generalControlHealth == ms.contour.scope.VpnControlHealth.VERIFIED
    val generalHealthFailed get() = generalControlHealth == ms.contour.scope.VpnControlHealth.FAILED
    fun recoveredCatalogue() = ms.contour.scope.GeneralVpnBackup.recovered(context)
    fun recoveredCatalogueDetails(catalogue:org.json.JSONObject) = ms.contour.scope.GeneralVpnBackup.details(catalogue)
    fun generalStatusTitle() = GeneralVpnPresentation.statusTitle(generalSelecting,active,busy,
        lifecycle==HostsVpnService.STATE_STOPPING,generalHealthVerified,generalHealthFailed,
        generalControlHealth==ms.contour.scope.VpnControlHealth.PENDING,lifecycle==HostsVpnService.STATE_ERROR)


    private var generalPlaceholders by mutableStateOf<Set<String>>(emptySet())
    fun isGeneralPlaceholder(id: String) = id in generalPlaceholders
    private var generalCatalogue by mutableStateOf<List<XrayProfileStore.Info>>(emptyList())
    private var selectedAux by mutableStateOf("")
    fun generalProfiles(): List<GeneralVpnProfile> {
        val fromSource = generalSources.flatMap { source -> generalMembership[source.id].orEmpty() }.toSet()
        return generalCatalogue.map { p -> GeneralVpnProfile(p.id,p.name.ifBlank { p.endpoint },p.type,p.endpoint,
            generalDetails[p.id].orEmpty(),p.id in fromSource,p.id in generalFavorites,serverPings[p.id],
            if(mode==VpnMode.SINGBOX)p.id==selectedAux else p.id==selectedServer,
            active && p.id==runningProfileId,p.id in generalPlaceholders) }
    }
    private var generalMembership by mutableStateOf<Map<String,Set<String>>>(emptyMap())
    fun chooseGeneralColumns(value: Int) {
        generalColumns = value.coerceIn(1,3); generalPrefs.edit().putInt("columns",generalColumns).apply()
    }
    fun toggleGeneralFavorite(id: String) {
        generalFavorites = if (id in generalFavorites) generalFavorites-id else generalFavorites+id
        generalPrefs.edit().putStringSet("favorites",generalFavorites).apply()
    }
    private fun reloadGeneral() {
        val placeholders=HashSet<String>()
        generalDetails = serverList.associate { p -> p.id to runCatching {
            val parsed = ms.contour.scope.XrayProfileParser.parse(servers.raw(p.id))
            if(ms.contour.scope.XrayProfileParser.isErrorPlaceholder(parsed))placeholders+=p.id
            val stream = parsed.outbound?.optJSONObject("streamSettings")
            listOfNotNull(stream?.optString("network")?.takeIf { it.isNotBlank() && it != "tcp" },
                stream?.optString("security")?.takeIf { it.isNotBlank() && it != "none" }).joinToString(" · ")
        }.getOrElse { if(servers.isErrorPlaceholder(p.id))placeholders+=p.id;"" } }
        generalCatalogue=generalRepo.catalogue()
        selectedAux=state.getString(HostsVpnService.EXTRA_SINGBOX_ID,"").orEmpty()
        generalDetails=generalDetails+generalCatalogue.filter{it.id.startsWith("uce:")}.associate{it.id to "sing-box"}
        generalPlaceholders=placeholders
        val sources = generalRepo.sources()
        generalMembership = sources.associate { it.id to it.members }
        generalSources = sources.map { GeneralVpnSource(it.id,it.name,it.host,it.members.count { member -> member !in placeholders },it.updatedAt) }
    }
    fun importGeneral(raw: String, name: String, done: (String?) -> Unit) {
        if (generalLoading || generalSelecting) return
        generalLoading = true
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) { runCatching { generalRepo.importProfiles(raw,name) } }
            withContext(Dispatchers.IO) { reloadData() }
            generalLoading = false
            result.onSuccess { appliedNote = "Импорт: ${it.found}, новых: ${it.added}, пропущено: ${it.skipped}"+
                (if(it.placeholders>0)" (заглушек: ${it.placeholders})" else "")+(if(it.retried)". Совместимый формат" else "")+
                ". Выбранный сервер не изменён"; done(null) }
                .onFailure { done(ms.contour.scope.GeneralVpnRepository.failure(it)) }
        }
    }
    fun refreshGeneral(id: String? = null) {
        if (generalLoading || generalSelecting) return
        generalLoading = true
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) { runCatching {
                val ids = id?.let(::listOf) ?: generalRepo.sources().map { it.id }
                var ok = 0; var failed = 0; var skipped = 0; var reason = ""
                for(source in ids)runCatching { generalRepo.refresh(source) }.onSuccess {ok++;skipped+=it.skipped}.onFailure {failed++;reason=ms.contour.scope.GeneralVpnRepository.failure(it)}
                "Обновлено: $ok, ошибок: $failed, пропущено строк: $skipped. Профили и выбор сохранены."+(if(failed>0)" "+reason else "")
            } }
            withContext(Dispatchers.IO) { reloadData() }
            generalLoading = false
            appliedNote = result.getOrElse { "Подписки не обновлены; прежние профили сохранены" }
        }
    }
    fun removeGeneralSource(id: String, cleanup: Boolean = false) = io {
        if(generalLoading||generalSelecting)return@io
        if(!cleanup){generalRepo.remove(id);return@io}
        val manager=ms.contour.scope.vpn.session.VpnSessionManager
        val ticket=manager.state.value.request
        val protected=generalFavorites+setOf(selectedServer,selectedAux,runningProfileId,reserveServer)
        var deleted=0
        if(!manager.selectWhileIdle(ticket){deleted=generalRepo.removeWithCleanup(id,true,protected){true}})
            appliedNote="Отключите VPN перед удалением профилей"
        else appliedNote="Подписка удалена; убрано непересекающихся профилей: $deleted. Выбранный профиль, резерв и избранные сохранены."
    }

    fun selectGeneral(id: String) {
        val auxiliary=id.startsWith("uce:")
        if(auxiliary && generalCatalogue.none{it.id==id}){appliedNote="Профиль недоступен";return}
        if(auxiliary && active){appliedNote="Для смены движка или профиля sing-box сначала отключите VPN";return}
        if(isGeneralPlaceholder(id)){appliedNote="Это сообщение поставщика, а не сервер. Обновите подписку и удалите заглушку.";return}
        if(!GeneralVpnPresentation.canSelect(generalLoading,generalSelecting,busy,active,serverActive && !VpnSettings.directMode(context))) {
            appliedNote="Дождитесь операции или выключите VPN другого режима";return
        }
        val version=++generalSelectionVersion
        generalSelecting=true
        generalSelectionJob=viewModelScope.launch {
            try {
                val manager=ms.contour.scope.vpn.session.VpnSessionManager
                val slot=manager.state.value
                val result=if(slot.phase.occupies) {
                    // Active Xray: the running service tests the new outbound, commits only
                    // its own matching receipt and rolls back on failure. Never preselect/restart here.
                    VpnRotation.switchActive(context,id)
                } else withContext(Dispatchers.IO) {
                    val committed=manager.selectWhileIdle(slot.request) {
                        if(version!=generalSelectionVersion) throw kotlinx.coroutines.CancellationException()
                        if(auxiliary) {
                            check(state.edit().putString(HostsVpnService.EXTRA_SINGBOX_ID,id).putString("desiredMode",HostsVpnService.MODE_SINGBOX).commit())
                        } else {
                            servers.select(id)
                            state.edit().putString("desiredMode",HostsVpnService.MODE_XRAY).apply()
                            VpnSettings.setDirectMode(context,false)
                        }
                    }
                    RotationReceipt.Result(committed,if(committed)"Сервер выбран для подключения" else "Выбор не применён: состояние VPN изменилось")
                }
                if(version!=generalSelectionVersion)return@launch
                withContext(Dispatchers.IO) { reloadData() }
                if(version!=generalSelectionVersion)return@launch
                if(result.verified)mode=if(auxiliary)VpnMode.SINGBOX else VpnMode.SERVER
                appliedNote=GeneralVpnPresentation.distinctNote(state.getString("message", "").orEmpty(),result.message).orEmpty()
            } catch(e:kotlinx.coroutines.CancellationException){throw e}
            catch(_: Exception) { if(version==generalSelectionVersion)appliedNote="Не удалось выбрать или проверить профиль" }
            finally { if(version==generalSelectionVersion){generalSelecting=false;generalSelectionJob=null} }
        }
    }
    fun deleteGeneral(id: String) = io {
        val actual=state.getString("profileId","").orEmpty()
        val lifecycleNow=state.getString(HostsVpnService.KEY_STATE,"")
        val activeNow=lifecycleNow==HostsVpnService.STATE_ACTIVE
        if(generalLoading || generalSelecting || lifecycleNow in listOf(HostsVpnService.STATE_STARTING,HostsVpnService.STATE_STOPPING) || activeNow && actual==id)appliedNote="Работающий или запускающийся профиль нельзя удалить"
        else {
            generalRepo.deleteProfile(id)
            if(id.startsWith("uce:") && state.getString(HostsVpnService.EXTRA_SINGBOX_ID,"")==id)
                state.edit().remove(HostsVpnService.EXTRA_SINGBOX_ID).apply()
        }
    }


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
    var targets by mutableStateOf(VpnSettings.targetApps(context)); private set
    var targetsExcluded by mutableStateOf(VpnSettings.targetsExcluded(context)); private set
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
            mitm = VpnSettings.mitm(context); blockQuic = VpnSettings.blockQuic(context)
            if (mitm) caInstalled = Mitm.caInstalled(context)
            val desired = state.getString("desiredMode", HostsVpnService.MODE_BASIC)
            mode = when (desired) {
                HostsVpnService.MODE_XRAY -> if (VpnSettings.directMode(context)) VpnMode.LOCAL else VpnMode.SERVER
                HostsVpnService.MODE_SINGBOX -> VpnMode.SINGBOX
                else -> VpnMode.HOSTS
            }
            reloadData()
            val session=ms.contour.scope.vpn.session.VpnSessionManager.state.value
            if (generalSelectionVersion==0L && ms.contour.scope.vpn.session.VpnSessionManager.userOwnsActiveXray(session.request))failoverTicket=session.request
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
        generalControlHealth = ms.contour.scope.VpnControlHealth.read(p)
        runningProfile = p.getString("profile", "") ?: ""
        val actualId = p.getString("profileId", "").orEmpty()
        if (actualId.isNotBlank() && actualId != runningProfileId && lifecycle == HostsVpnService.STATE_ACTIVE &&
            runningMode == HostsVpnService.MODE_XRAY) runCatching { selectedServer = servers.info().id }
        runningProfileId = actualId
        val bridge = ms.contour.scope.VpnBridgeTraffic.read(context)
        generalTrafficAvailable = bridge.available
        generalBridgeTotals = if (bridge.totalsAvailable) bridge.downBytesSinceSample to bridge.upBytesSinceSample else null
        generalUpRate = bridge.upBytesPerSecond
        generalDownRate = bridge.downBytesPerSecond
        generalConnectedForMillis = bridge.connectedForMillis
        val session = CaptureHub.session
        capturing = session != null && lifecycle == HostsVpnService.STATE_ACTIVE
        if (session != null) { seen = session.seen; written = session.written; writtenBytes = session.writtenBytes; flows = session.topFlows(25); session.flush() }
        files = CaptureHub.files(captureDir); finishing = CaptureHub.converting
    }

    private fun reloadData() {
        try {
            serverList = servers.profiles(); selectedServer = servers.info().id
            runCatching { reloadGeneral() }.onFailure { appliedNote = "Не удалось прочитать защищённые подписки" }
            hostProfiles = hosts.profiles()
            val current = hosts.activeProfile()
            entries = if (current == null) emptyList() else hosts.entries(current.id)
        } catch (e: Exception) { }
    }

    private fun io(block: () -> Unit) = viewModelScope.launch(Dispatchers.IO) { try { block() } catch (e: Exception) { appliedNote = e.message ?: "Не получилось" }; reloadData() }

    // ---------- включение и выключение ----------
    fun start() {
        if(mode==VpnMode.SERVER && isGeneralPlaceholder(selectedServer)){appliedNote="Выбран ошибочный профиль. Обновите подписку и выберите настоящий сервер.";return}
        if(generalSelecting || generalLoading){appliedNote="Дождитесь завершения выбора или импорта";return}
        generalSelectionVersion++
        appliedNote=""
        val service = when (mode) { VpnMode.HOSTS -> HostsVpnService.MODE_BASIC; VpnMode.SINGBOX -> HostsVpnService.MODE_SINGBOX; else -> HostsVpnService.MODE_XRAY }
        try { XrayProfilePreflight.cancel() } catch (e: Throwable) { }
        try {
            val ticket = ms.contour.scope.vpn.session.VpnSessionManager.startHosts(context, service, direct = mode == VpnMode.LOCAL)
            failoverTicket = if(mode==VpnMode.SERVER)ticket else 0L
        } catch (e: Exception) { failoverTicket=0L; appliedNote = e.message ?: "VPN не запущен" }

    }

    fun stop() {
        failoverTicket=0L;generalSelectionVersion++;generalSelectionJob?.cancel();generalSelectionJob=null;generalSelecting=false;appliedNote=""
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
        if(generalLoading || generalSelecting){done("Дождитесь завершения текущей операции");return@launch}
        val error = withContext(Dispatchers.IO) { try { servers.importFromCatalogue(raw.trim(), booleanArrayOf(false)); null } catch (e: Exception) { ms.contour.scope.GeneralVpnRepository.failure(e) } }
        withContext(Dispatchers.IO) { reloadData() }; done(error)
    }
    fun refreshServers() = io { }

    fun prepareServerConnection(id: String, done: (Boolean) -> Unit) = viewModelScope.launch {
        val manager=ms.contour.scope.vpn.session.VpnSessionManager
        val slot=manager.state.value
        val selected = withContext(Dispatchers.IO) {
            runCatching { manager.selectWhileIdle(slot.request) { servers.select(id) } }.getOrDefault(false).also { reloadData() }
        }
        if (selected) mode = VpnMode.SERVER
        else appliedNote = "Сервер недоступен"
        done(selected)
    }

    fun selectServer(id: String) = selectGeneral(id)
    fun renameServer(id: String, name: String) = io { generalRepo.renameProfile(id, name.trim()) }
    fun deleteServer(id: String) = deleteGeneral(id)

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
    /** Editing is explicit and never restarts a tunnel from a settings sheet. */
    internal fun chooseTargets(scope: DeviceAppScope): Boolean {
        val slot = ms.contour.scope.vpn.session.VpnSessionManager.slot
        if (active || busy || slot.owner?.family == ms.contour.scope.vpn.session.VpnFamily.HOSTS && slot.phase.occupies) return false
        val target = scope.savedSelection() ?: return false
        VpnSettings.saveAppScope(context, target.first, target.second)
        targets = target.first; targetsExcluded = target.second
        return true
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
        if(id.startsWith("uce:")){appliedNote="Резервная горячая смена пока только Xray";return}
        if(id!=reserveServer && isGeneralPlaceholder(id)){appliedNote="Диагностическую заглушку нельзя использовать как резерв";return}
        reserveServer = if (reserveServer == id) "" else id
        failoverPrefs.edit().putString("reserve", reserveServer).apply()
    }

    fun enableAutoFailover(on: Boolean) { autoFailover = on; failoverPrefs.edit().putBoolean("auto", on).apply() }

    /** Если подключение через сервер закончилось ошибкой, включает резервный сервер; не больше двух переключений за серию ошибок. */
    private suspend fun watchFailover() {
        while (viewModelScope.isActive) {
            delay(3000)
            if (lifecycle == HostsVpnService.STATE_ACTIVE) { failoverSwitches = 0; errorSince = 0; continue }
            val ticket=failoverTicket
            val slot=ms.contour.scope.vpn.session.VpnSessionManager.state.value
            if (lifecycle != HostsVpnService.STATE_ERROR || !autoFailover || mode != VpnMode.SERVER ||
                !GeneralVpnPresentation.canRetryFailedSession(ticket,slot) || generalSelecting || generalLoading) { errorSince = 0; continue }
            if (errorSince == 0L) errorSince = android.os.SystemClock.elapsedRealtime()
            if (android.os.SystemClock.elapsedRealtime() - errorSince < 4000 || failoverSwitches >= 2) continue
            val reserve = serverList.firstOrNull { it.id == reserveServer && it.id != selectedServer && !isGeneralPlaceholder(it.id) } ?: continue
            val failed = serverList.firstOrNull { it.id == selectedServer }
            failoverSwitches++; errorSince = 0
            val selected=withContext(Dispatchers.IO) {
                if(failoverTicket!=ticket || !GeneralVpnPresentation.canRetryFailedSession(ticket,ms.contour.scope.vpn.session.VpnSessionManager.state.value))false
                else runCatching { servers.select(reserve.id); reloadData() }.isSuccess
            }
            if(!selected || failoverTicket!=ticket || !autoFailover || mode!=VpnMode.SERVER || generalSelecting || generalLoading ||
                !GeneralVpnPresentation.canRetryFailedSession(ticket,ms.contour.scope.vpn.session.VpnSessionManager.state.value))continue
            reserveServer = failed?.id?.takeUnless(::isGeneralPlaceholder) ?: ""
            failoverPrefs.edit().putString("reserve", reserveServer).apply()
            failoverNote = "Сервер «${failed?.name?.ifEmpty { failed.endpoint } ?: "—"}» не подключился — пробуем резервный «${reserve.name.ifEmpty { reserve.endpoint }}»"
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
                if(isGeneralPlaceholder(info.id))continue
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
        val best = serverPings.filter { (id,ping) -> ping>=0 && !isGeneralPlaceholder(id) }.minByOrNull { it.value } ?: return
        if (best.key == selectedServer && serverActive) return
        selectServer(best.key)
    }
}

@Composable
internal fun DeviceRoutingPanel(page: Int, importLink: String?, onImportDone: () -> Unit,
                                requestedServer: String?, deviceProfile: Boolean,
                                selectSingBox: Boolean, onScanner: () -> Unit, onPage: (Int) -> Unit,
                                qrScanner: @Composable ((String) -> Unit, () -> Unit) -> Unit,
                                vm: VpnViewModel = viewModel()) {
    val context = LocalContext.current
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == Activity.RESULT_OK) vm.start() else toast(context, "Без разрешения VPN включить нельзя")
    }
    fun connect() {
        if (vm.mode == VpnMode.SERVER && vm.selectedServer.isEmpty()) { toast(context, "Сначала добавьте сервер"); onPage(1); return }
        if (vm.mode == VpnMode.SINGBOX && context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
                .getString(HostsVpnService.EXTRA_SINGBOX_ID, "").isNullOrBlank()) {
            toast(context, "Сначала выберите проверенный профиль sing-box в сканере")
            onScanner(); return
        }
        val prepare = runCatching { ms.contour.scope.vpn.session.VpnSessionManager.consentIntent(context) }.getOrElse {
            toast(context, "Не удалось запросить разрешение VPN"); return
        }
        if (prepare != null) permission.launch(prepare) else vm.start()
    }
    LaunchedEffect(selectSingBox) { if (selectSingBox) vm.mode = VpnMode.SINGBOX }
    LaunchedEffect(requestedServer) { vm.refreshServers() }
    LaunchedEffect(importLink,vm.generalLoading,vm.generalSelecting) {
        if (!importLink.isNullOrBlank() && !vm.generalLoading && !vm.generalSelecting) {
            vm.importGeneral(importLink,"") { error -> toast(context,error ?: "Профили импортированы из QR-кода");onImportDone() }
        }
    }
    if (deviceProfile && page == 8) {
        GeneralVpnDashboard(vm, ::connect, onPage, qrScanner)
        return
    }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp)) {
        Spacer(Modifier.height(8.dp))
        if (deviceProfile && page == 8) StatusCard(vm, onConnect = ::connect, onReason = { onPage(5) })
        if (vm.appliedNote.isNotEmpty()) {
            Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).clickable { vm.appliedNote = "" }.padding(horizontal = 4.dp, vertical = 2.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Rounded.Bolt, null, tint = tones.good, modifier = Modifier.size(16.dp)); Spacer(Modifier.width(6.dp))
                Text(vm.appliedNote, style = MaterialTheme.typography.bodySmall, color = tones.good)
            }
        }
        Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(bottom = 12.dp)) {
            when (page) {
                0 -> HostsTab(vm)
                1 -> ServersTab(vm, requestedServer) { id -> vm.selectServer(id); onPage(8) }
                2 -> DnsTab(vm)
                3 -> RoutesTab(vm)
                6 -> RotationTab(vm)
                8 -> VpnMainTab(vm, onTab = onPage)
                9 -> MoreTab(onTab = onPage)
                10 -> DeviceAppScopeCard(vm)
                else -> LogTab(vm)
            }
        }
    }
}

@Composable
private fun StatusCard(vm: VpnViewModel, onConnect: () -> Unit, onReason: () -> Unit) {
    val context = LocalContext.current
    val t = tones
    val error = vm.lifecycle == HostsVpnService.STATE_ERROR
    val title = when {
        vm.lifecycle == HostsVpnService.STATE_STARTING -> "Подключаемся…"
        vm.lifecycle == HostsVpnService.STATE_STOPPING -> "Отключаемся…"
        vm.active && vm.runningMode == HostsVpnService.MODE_BASIC -> "Свои адреса действуют"
        vm.serverActive -> "Подключено через сервер"
        vm.singBoxActive -> "Подключено через sing-box"
        vm.active -> "Трафик идёт через приложение"
        error -> "Не удалось подключиться"
        else -> "VPN выключен"
    }
    SoftCard(color = when { vm.active -> t.goodSoft; error -> t.badSoft; else -> MaterialTheme.colorScheme.surfaceContainerLowest }, padding = 10.dp) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconBadge(if (vm.active) Icons.Rounded.Shield else Icons.Rounded.ShieldMoon, if (vm.active) t.good else if (error) t.bad else MaterialTheme.colorScheme.outline,
                MaterialTheme.colorScheme.surfaceContainerLow, 38.dp)
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                val sub = if ((vm.serverActive || vm.singBoxActive) && vm.runningProfile.isNotEmpty()) vm.runningProfile else vm.message
                if (sub.isNotEmpty()) Text(sub, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(8.dp))
            if (vm.active || vm.busy) Button(onClick = { vm.stop() }, colors = ButtonDefaults.buttonColors(containerColor = t.bad), contentPadding = PaddingValues(horizontal = 14.dp)) { Text(if (vm.busy) "Отмена" else "Выключить") }
            else Button(onClick = onConnect, contentPadding = PaddingValues(horizontal = 14.dp)) { Icon(Icons.Rounded.PowerSettingsNew, null, Modifier.size(16.dp)); Spacer(Modifier.width(4.dp)); Text("Включить") }
        }
        if (!vm.active && !vm.busy) {
            Row(Modifier.padding(top = 6.dp).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                VpnMode.entries.forEach { m -> FilterChip(selected = vm.mode == m, onClick = { vm.mode = m }, label = { Text(m.title) }) }
            }
            Text(vm.mode.text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 2.dp))
        }
        if (error) TextButton(onClick = onReason) { Text("Показать причину сбоя") }
        if (error && vm.message.contains("VPN", true)) TextButton(onClick = {
            try { context.startActivity(VpnNetworkCoordinator.settingsIntent()) } catch (e: Exception) { toast(context, "Откройте Настройки → VPN") }
        }) { Text("Открыть настройки VPN в системе") }
    }
}

// ------------------------------------------------------------------ Адреса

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
        ContourSheet(onDismissRequest = { importing = false }) {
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
    ContourSheet(onDismissRequest = onClose) {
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
private fun ServersTab(vm: VpnViewModel, requestedServer: String?, onSelectServer: (String) -> Unit) {
    val context = LocalContext.current
    var adding by remember { mutableStateOf(false) }
    var menu by remember { mutableStateOf<XrayProfileStore.Info?>(null) }
    var rename by remember { mutableStateOf<XrayProfileStore.Info?>(null) }
    val t = tones
    SectionTitle("Серверы")
    Text("Серверы Xray и прокси SOCKS5 / HTTP CONNECT. HTTP CONNECT передаёт TCP.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(8.dp))
    vm.serverList.firstOrNull { it.id == requestedServer }?.let { profile ->
        val connected = vm.serverActive && vm.runningProfileId == profile.id
        SoftCard(color = t.infoSoft, modifier = Modifier.padding(bottom = 8.dp)) {
            Text(profile.name, style = MaterialTheme.typography.titleSmall)
            Text("${profile.type} · ${profile.endpoint}", style = MaterialTheme.typography.bodySmall)
            Button(onClick = { onSelectServer(profile.id) }, enabled = !vm.busy && !connected,
                modifier = Modifier.padding(top = 6.dp)) {
                Text(when {
                    connected -> "Подключено"
                    vm.active -> "Переключить VPN"
                    else -> "Выбрать для подключения"
                })
            }
        }
    }
    if (vm.serverList.size > 1) {
        Row(Modifier.fillMaxWidth().padding(bottom = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = { vm.pingServers() }, enabled = !vm.pingingServers, modifier = Modifier.weight(1f)) {
                if (vm.pingingServers) CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp) else Icon(Icons.Rounded.NetworkPing, null, Modifier.size(18.dp))
                Spacer(Modifier.width(6.dp)); Text("TCP-пинг")
            }
            if (vm.serverPings.isNotEmpty()) OutlinedButton(onClick = { vm.switchToFastest() }) { Text("Мин. TCP-пинг") }
        }
    }
    if (vm.serverList.size > 1) {
        Row(Modifier.fillMaxWidth().padding(bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Автопереключение на резервный", style = MaterialTheme.typography.titleSmall)
                Text(if (vm.reserveServer.isEmpty()) "Выберите резервный сервер в меню «⋮» у сервера" else "Если подключение не удалось, включим резервный сервер", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Switch(checked = vm.autoFailover, onCheckedChange = { vm.enableAutoFailover(it) }, enabled = vm.reserveServer.isNotEmpty())
        }
        if (vm.failoverNote.isNotEmpty()) Text(vm.failoverNote, style = MaterialTheme.typography.bodySmall, color = t.warn, modifier = Modifier.padding(bottom = 8.dp))
    }
    if (vm.serverList.isEmpty()) SoftCard { Text("Серверов пока нет. Добавьте ссылку вида vless://… или готовую конфигурацию.", style = MaterialTheme.typography.bodyMedium) }
    vm.serverList.forEach { s ->
        val selected = s.id == vm.selectedServer
        val running = vm.serverActive && vm.runningProfileId == s.id
        val ping = vm.serverPings[s.id]
        val placeholder = vm.isGeneralPlaceholder(s.id)
        SoftCard(padding = 14.dp, onClick = { if(placeholder)menu=s else if (!selected) vm.selectServer(s.id) }, modifier = Modifier.padding(bottom = 8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                RadioButton(selected = selected, onClick = { if (!selected) vm.selectServer(s.id) },enabled=!placeholder)
                Column(Modifier.weight(1f)) {
                    Text(s.name.ifEmpty { s.endpoint }, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(s.type.uppercase() + " · " + s.endpoint, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                if (placeholder) Pill("Заглушка",t.bad,t.badSoft)
                else if (ping != null) Pill(if (ping >= 0) "$ping мс" else "нет ответа", if (ping in 0..150) t.good else if (ping < 0) t.bad else t.warn, if (ping in 0..150) t.goodSoft else if (ping < 0) t.badSoft else t.warnSoft)
                if (vm.reserveServer == s.id) Pill("Резерв", t.info, t.infoSoft)
                if (running) Pill("Работает", t.good, t.goodSoft)
                IconButton(onClick = { menu = s }) { Icon(Icons.Rounded.MoreVert, "Ещё") }
            }
        }
    }
    Button(onClick = { adding = true }, modifier = Modifier.fillMaxWidth()) { Icon(Icons.Rounded.Add, null); Spacer(Modifier.width(6.dp)); Text("Добавить сервер") }
    if (vm.serverActive) Text("Другой сервер сначала проверяется ядром; при отказе остаётся прежний профиль.", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline, modifier = Modifier.padding(top = 6.dp))

    if (adding) {
        var raw by remember { mutableStateOf("") }
        ContourSheet(onDismissRequest = { adding = false }) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp).padding(bottom = 28.dp).verticalScroll(rememberScrollState())) {
                Text("Новый сервер", style = MaterialTheme.typography.titleLarge)
                Spacer(Modifier.height(8.dp))
                BigField(raw, { raw = it }, "vless://…, vmess://…, trojan://…, ss://… или JSON", singleLine = false, minLines = 4, mono = true, keyboard = KeyboardType.Text)
                Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = {
                        val clip = (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).primaryClip
                        raw = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString() ?: raw
                    }) { Text("Из буфера") }
                    Button(onClick = { vm.addServer(raw) { error -> if (error == null) { adding = false; toast(context, "Сервер добавлен") } else toast(context, error) } }, enabled = raw.isNotBlank(), modifier = Modifier.weight(1f)) { Text("Сохранить") }
                }
            }
        }
    }
    menu?.let { s ->
        AlertDialog(onDismissRequest = { menu = null }, title = { Text(s.name.ifEmpty { s.endpoint }) }, text = {
            Column {
                Text(s.type.uppercase() + " · " + s.endpoint)
                if(vm.isGeneralPlaceholder(s.id))Text("Поставщик вернул ошибку вместо сервера. Обновите подписку и удалите эту запись.")
                else if (s.id != vm.selectedServer) TextButton(onClick = { vm.setReserve(s.id); menu = null }) { Text(if (vm.reserveServer == s.id) "Убрать из резерва" else "Сделать резервным") }
            }
        },
            confirmButton = { if(!vm.isGeneralPlaceholder(s.id))TextButton(onClick = { rename = s; menu = null }) { Text("Переименовать") }
                else TextButton(onClick={menu=null}){Text("Закрыть")} },
            dismissButton = { TextButton(onClick = { if(vm.isGeneralPlaceholder(s.id))vm.deleteGeneral(s.id) else vm.deleteServer(s.id); menu = null }, colors = ButtonDefaults.textButtonColors(contentColor = t.bad)) { Text("Удалить") } })
    }
    rename?.let { s -> TextDialog("Название сервера", s.name, "Например: Амстердам", onClose = { rename = null }) { vm.renameServer(s.id, it); rename = null } }
}

// ------------------------------------------------------------------ Маршруты (доменная разводка)

@Composable
private fun RoutesTab(vm: VpnViewModel) {
    val context = LocalContext.current
    var domain by remember { mutableStateOf("") }
    var direct by remember { mutableStateOf(true) }
    LaunchedEffect(Unit) { vm.loadSplitRules(); vm.loadHostRules() }
    SectionTitle("Домены напрямую и через тоннель")
    Text("Работает в режиме «Через сервер». Можно пустить отдельный сайт мимо VPN (например, если он не работает из-за сервера или через него медленнее) или, наоборот, обязательно завернуть в тоннель.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(10.dp))
    SoftCard {
        BigField(domain, { domain = it }, "Домен: example.com", leading = Icons.Rounded.Public, keyboard = KeyboardType.Ascii, mono = true)
        Spacer(Modifier.height(10.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(selected = direct, onClick = { direct = true }, label = { Text("Напрямую") }, leadingIcon = { Icon(Icons.Rounded.OpenInNew, null, Modifier.size(18.dp)) })
            FilterChip(selected = !direct, onClick = { direct = false }, label = { Text("Через тоннель") }, leadingIcon = { Icon(Icons.Rounded.Shield, null, Modifier.size(18.dp)) })
        }
        Button(onClick = { if (domain.isNotBlank()) { vm.addSplitRule(domain, direct); domain = "" } }, modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
            Icon(Icons.Rounded.Add, null); Spacer(Modifier.width(6.dp)); Text("Добавить правило")
        }
    }
    if (vm.splitRules.isEmpty()) {
        Spacer(Modifier.height(8.dp))
        EmptyState(Icons.Rounded.Rule, "Правил пока нет", "Весь трафик идёт через выбранный сервер.")
    } else {
        Spacer(Modifier.height(10.dp))
        vm.splitRules.forEach { (host, isDirect) ->
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Pill(if (isDirect) "Напрямую" else "Тоннель", if (isDirect) tones.warn else tones.good, if (isDirect) tones.warnSoft else tones.goodSoft)
                Spacer(Modifier.width(10.dp))
                Text(host, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                IconButton(onClick = { vm.removeSplitRule(host) }) { Icon(Icons.Rounded.DeleteOutline, "Удалить") }
            }
        }
    }

    Spacer(Modifier.height(24.dp))
    SectionTitle("Блокировка по хосту")
    Text("Домены и адреса из списка обрываются на самом туннеле — ответа от них не будет, независимо от того, напрямую они идут или через сервер.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(10.dp))
    var blockHost by remember { mutableStateOf("") }
    SoftCard {
        BigField(blockHost, { blockHost = it }, "Домен или адрес: ads.example.com", leading = Icons.Rounded.Block, keyboard = KeyboardType.Ascii, mono = true,
            onGo = { if (blockHost.isNotBlank()) { vm.addBlockedHost(blockHost); blockHost = "" } })
        Button(onClick = { if (blockHost.isNotBlank()) { vm.addBlockedHost(blockHost); blockHost = "" } }, modifier = Modifier.fillMaxWidth().padding(top = 10.dp),
            colors = ButtonDefaults.buttonColors(containerColor = tones.bad)) { Icon(Icons.Rounded.Block, null); Spacer(Modifier.width(6.dp)); Text("Заблокировать") }
    }
    if (vm.blockedHosts.isEmpty()) {
        Spacer(Modifier.height(8.dp))
        EmptyState(Icons.Rounded.Block, "Список пуст", "Ничего не блокируется.")
    } else {
        Spacer(Modifier.height(10.dp))
        vm.blockedHosts.forEach { host ->
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Pill("Блок", tones.bad, tones.badSoft)
                Spacer(Modifier.width(10.dp))
                Text(host, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                IconButton(onClick = { vm.removeBlockedHost(host) }) { Icon(Icons.Rounded.DeleteOutline, "Удалить") }
            }
        }
    }

    Spacer(Modifier.height(24.dp))
    SectionTitle("Подсветка в журнале")
    Text("Эти домены и адреса не блокируются — они просто отмечаются в записи трафика и попадают в экспорт, чтобы их легко найти.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Spacer(Modifier.height(10.dp))
    var highlightHost by remember { mutableStateOf("") }
    SoftCard {
        BigField(highlightHost, { highlightHost = it }, "Домен или адрес", leading = Icons.Rounded.Highlight, keyboard = KeyboardType.Ascii, mono = true,
            onGo = { if (highlightHost.isNotBlank()) { vm.addHighlightedHost(highlightHost); highlightHost = "" } })
        Button(onClick = { if (highlightHost.isNotBlank()) { vm.addHighlightedHost(highlightHost); highlightHost = "" } }, modifier = Modifier.fillMaxWidth().padding(top = 10.dp)) {
            Icon(Icons.Rounded.Highlight, null); Spacer(Modifier.width(6.dp)); Text("Отмечать")
        }
    }
    if (vm.highlightedHosts.isNotEmpty()) {
        Spacer(Modifier.height(10.dp))
        vm.highlightedHosts.forEach { host ->
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Pill("Отметка", tones.info, tones.infoSoft)
                Spacer(Modifier.width(10.dp))
                Text(host, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, modifier = Modifier.weight(1f), maxLines = 1, overflow = TextOverflow.Ellipsis)
                IconButton(onClick = { vm.removeHighlightedHost(host) }) { Icon(Icons.Rounded.DeleteOutline, "Удалить") }
            }
        }
    }
}

// ------------------------------------------------------------------ DNS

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
