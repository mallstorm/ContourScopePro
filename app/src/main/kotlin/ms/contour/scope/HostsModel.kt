package ms.contour.scope

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import ms.contour.scope.vpn.session.VpnSessionManager
import java.io.File
import java.net.InetAddress
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.concurrent.thread

/** Окна экрана Hosts: одно активное, без вложенных AlertDialog из старых View. */
sealed interface HostsDialog {
    class Info(val title: String, val text: String, val neutral: Pair<String, () -> Unit>? = null) : HostsDialog
    class Confirm(val title: String, val text: String, val ok: String, val neutral: Pair<String, () -> Unit>? = null, val onCancel: (() -> Unit)? = null, val onOk: () -> Unit) : HostsDialog
    class Choice(val title: String, val text: String?, val items: List<Pair<String, () -> Unit>>) : HostsDialog
    /** [onOk] сам закрывает окно (dialog = null) при успехе; при ошибке окно остаётся с введённым текстом. */
    class Input(val title: String, val text: String?, val initial: String, val hint: String, val multiline: Boolean, val ok: String, val onOk: (String) -> Unit) : HostsDialog
    class EntryEditor(val source: HostsEntry?) : HostsDialog
    class Viewer(val title: String, val text: String, val action: Pair<String, () -> Unit>? = null, val neutral: Pair<String, () -> Unit>? = null) : HostsDialog
}

/** Снимок состояния службы VPN из её настроек: служба — единственный источник правды о жизненном цикле. */
data class HostsVpnState(
    val lifecycle: String = HostsVpnService.STATE_OFF, val active: Boolean = false, val message: String = "", val mode: String = "",
    val endpoint: String = "", val core: String = "", val profileId: String = "", val profileName: String = ""
) {
    val starting get() = lifecycle == HostsVpnService.STATE_STARTING
    val running get() = lifecycle == HostsVpnService.STATE_ACTIVE
    val stopping get() = lifecycle == HostsVpnService.STATE_STOPPING
    val busy get() = starting || running || stopping
}

/** Логика экрана Hosts; интерфейс только читает состояния и вызывает методы. Поведение перенесено из прежней HostsActivity без изменений. */
class HostsModel(
    private val a: ComponentActivity,
    private val requestConsent: (Intent) -> Unit,
    private val requestImport: () -> Unit,
    private val requestExport: (String) -> Unit
) {
    val store = HostsStore(a)
    val xrayStore = XrayProfileStore(a)

    var dialog by mutableStateOf<HostsDialog?>(null)
    /** Сообщение поверх открытого окна (ошибки проверки), чтобы не терять введённый текст. */
    var notice by mutableStateOf<HostsDialog.Info?>(null)
    var capability by mutableStateOf<HostsRootManager.Capability?>(null)
    var profiles by mutableStateOf<List<HostsStore.Profile>>(emptyList())
    var profile by mutableStateOf<HostsStore.Profile?>(null)
    var entries by mutableStateOf<List<HostsEntry>>(emptyList())
    var xrayList by mutableStateOf<List<XrayProfileStore.Info>>(emptyList())
    var xrayInfo by mutableStateOf(XrayProfileStore.Info())
    var vpn by mutableStateOf(HostsVpnState())
    var working by mutableStateOf("")
    var xrayTesting by mutableStateOf(false)
    private var systemText = ""
    private var pendingMode = HostsVpnService.MODE_BASIC
    private var pendingStart = false

    private val prefs get() = a.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)

    init {
        VpnSessionManager.recover(a)
        profile = store.activeProfile()
        reloadAll()
        detect()
    }

    // ---------------------------------------------------------------- состояние

    fun reloadAll() { reloadProfiles(); reloadEntries(); reloadXray(); poll() }
    fun reloadProfiles() { profiles = store.profiles(); profile = profile?.let { p -> profiles.firstOrNull { it.id == p.id } } ?: store.activeProfile() }
    fun reloadEntries() { entries = profile?.let { store.entries(it.id) } ?: emptyList() }
    fun reloadXray() { xrayList = xrayStore.profiles(); xrayInfo = xrayStore.info() }

    /** Раз в секунду: разбор состояния службы и подписей (как делал старый refreshState). */
    fun poll() {
        VpnSessionManager.recover(a)
        val p = prefs
        val on = p.getBoolean("active", false)
        val lifecycle = p.getString(HostsVpnService.KEY_STATE, if (on) HostsVpnService.STATE_ACTIVE else HostsVpnService.STATE_OFF) ?: HostsVpnService.STATE_OFF
        var message = p.getString("message", "") ?: ""
        val heartbeat = p.getLong("heartbeatAt", 0L); val changedAt = p.getLong("changedAt", 0L); val now = System.currentTimeMillis()
        if (lifecycle == HostsVpnService.STATE_ACTIVE && (heartbeat <= 0L || now - heartbeat > 20_000L)) message = "Ожидание heartbeat службы…"
        else if (lifecycle == HostsVpnService.STATE_STARTING && changedAt > 0L && now - changedAt > 45_000L) message = "Запуск занимает слишком долго · нажмите «Отменить»"
        else if (lifecycle == HostsVpnService.STATE_STOPPING && changedAt > 0L && now - changedAt > 15_000L) message = "Ожидание завершения службы…"
        vpn = HostsVpnState(lifecycle, on, message, p.getString("mode", "") ?: "", p.getString("endpoint", "") ?: "", p.getString("coreVersion", "") ?: "",
            p.getString("profileId", "") ?: "", p.getString("profile", "") ?: "")
        xrayInfo = xrayStore.info()
        if (xrayList.size != xrayStore.profiles().size) reloadXray()
    }

    val arm64: Boolean get() = Build.SUPPORTED_ABIS.any { it.equals("arm64-v8a", true) }

    val statusTitle: String get() {
        val c = capability ?: return "Проверка доступа…"
        var mode = if (c.magisk) "Root + Magisk" else if (c.root) "Root без Magisk" else "Без root"
        mode += when {
            vpn.starting -> " · VPN запускается"; vpn.stopping -> " · VPN останавливается"
            vpn.active && vpn.running -> " · " + if (vpn.mode == "XRAY") "Hosts + Xray" else "Hosts BASIC"
            vpn.lifecycle == HostsVpnService.STATE_ERROR -> " · ошибка VPN"
            else -> ""
        }
        return mode
    }

    val statusDetails: String get() {
        val c = capability ?: return "Определяю root, Magisk и системный hosts"
        val lines = ArrayList<String>()
        lines += if (c.readable) "Файл: ${c.path}" else "Системный файл недоступен"
        if (c.message.isNotEmpty()) lines += c.message
        if (vpn.message.isNotEmpty()) lines += vpn.message
        if (vpn.active && vpn.endpoint.isNotEmpty()) lines += "Сервер: ${vpn.endpoint}"
        if (vpn.active && vpn.core.isNotEmpty()) lines += "Xray core: ${vpn.core}"
        return lines.joinToString("\n")
    }

    val xraySummary: String get() {
        if (!xrayInfo.configured) return "Добавьте первый профиль: VLESS, VMess, Trojan, Shadowsocks или JSON"
        var text = "Выбран: ${xrayInfo.type} · ${xrayInfo.name}"
        if (xrayInfo.endpoint.isNotEmpty()) text += "\nСервер: ${xrayInfo.endpoint}"
        text += "\nПрофилей: ${xrayList.size}" + if (arm64) " · ARM64 готов" else " · ABI Xray не поддерживается"
        if (vpn.running && vpn.mode == HostsVpnService.MODE_XRAY && vpn.profileName.isNotEmpty())
            text += "\nVPN сейчас: ${vpn.profileName}" + if (vpn.profileId == xrayInfo.id) "" else " · выбран другой"
        return text
    }

    val countText: String get() {
        if (profile == null) return ""
        return "Записей: ${entries.size} · активно: ${entries.count { it.enabled }}"
    }

    val canTestXray get() = !vpn.busy && !xrayTesting && !XrayProfilePreflight.isRunning() && xrayInfo.configured

    // ---------------------------------------------------------------- система

    fun detect() {
        capability = null
        thread(name = "HostsCapability") {
            val c = HostsRootManager.detect()
            var text = ""
            try { text = HostsRootManager.readCurrent(c) } catch (_: Exception) { }
            a.runOnUiThread { capability = c; if (text.isNotEmpty()) systemText = text }
        }
    }

    fun importSystemHosts() {
        if (systemText.isNotEmpty()) { confirmImportText(systemText, "системного hosts"); return }
        detect(); toast("Сначала выполняется проверка доступа")
    }

    private fun confirmImportText(raw: String, source: String) {
        val p = profile ?: return
        val parsed = HostsParser.parse(raw, p.id)
        val message = "Найдено записей: ${parsed.entries.size}\nЗамена затронет текущий профиль. Комментарии вне записей доступны в сыром редакторе." +
            if (parsed.issues.isEmpty()) "" else "\nЗамечаний: ${parsed.issues.size}"
        dialog = HostsDialog.Confirm("Импорт из $source", message, "Импортировать") {
            store.replaceEntries(p.id, parsed.entries); reloadEntries(); showIssuesIfNeeded(parsed)
        }
    }

    fun onImportPicked(uri: Uri) { try { confirmImportText(readUri(uri), "файла") } catch (e: Exception) { error(e) } }
    fun onExportPicked(uri: Uri, text: String) {
        try {
            (a.contentResolver.openOutputStream(uri, "w") ?: throw IllegalStateException("Не удалось открыть файл")).use { it.write(text.toByteArray(StandardCharsets.UTF_8)); it.flush() }
            toast("Hosts экспортирован")
        } catch (e: Exception) { error(e) }
    }

    fun exportName(): String = "contour-hosts-" + SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(Date()) + ".hosts"
    fun exportText(): String = currentCandidate()
    fun openImport() = requestImport()
    fun openExport(text: String) = requestExport(text)

    private fun readUri(uri: Uri): String {
        val input = if (uri.scheme == "file") File(uri.path!!).inputStream() else a.contentResolver.openInputStream(uri)
        if (input == null) throw IllegalStateException("Не удалось открыть файл")
        input.use { stream ->
            val reader = stream.bufferedReader(StandardCharsets.UTF_8)
            val out = StringBuilder(); val buf = CharArray(8192)
            while (true) {
                val n = reader.read(buf); if (n < 0) break
                if (out.length + n > 4 * 1024 * 1024) throw IllegalArgumentException("Файл hosts больше 4 МБ")
                out.append(buf, 0, n)
            }
            return out.toString()
        }
    }

    // ---------------------------------------------------------------- записи

    private fun validation(): HostsParser.Result = HostsParser.parse(HostsParser.buildManagedBlock(store.entries(profile!!.id)), profile!!.id)

    fun showValidation() { val r = validation(); showIssues(r, if (r.hasErrors()) "Проверка не пройдена" else "Профиль валиден") }
    private fun showIssuesIfNeeded(r: HostsParser.Result) { if (r.issues.isNotEmpty()) showIssues(r, "Импорт завершён с замечаниями") }
    fun showIssues(r: HostsParser.Result, title: String) {
        val sb = StringBuilder("Записей: ${r.entries.size} · активно: ${r.enabledCount()}\n")
        if (r.issues.isEmpty()) sb.append("Ошибок и конфликтов не найдено.") else r.issues.forEach { sb.append("\n• ").append(it.toString()) }
        notice = HostsDialog.Info(title, sb.toString())
    }

    fun editEntry(source: HostsEntry?) { dialog = HostsDialog.EntryEditor(source) }

    /** Сохранение из редактора; возвращает true, когда окно можно закрыть. */
    fun saveEntry(source: HostsEntry?, address: String, hosts: String, comment: String, enabled: Boolean): Boolean {
        val p = profile ?: return false
        val entry = if (source == null) HostsEntry() else copy(source)
        val line = address.trim() + " " + hosts.trim() + if (comment.trim().isNotEmpty()) " # " + comment.trim() else ""
        val parsed = HostsParser.parse(line, p.id)
        if (parsed.hasErrors() || parsed.entries.isEmpty()) { showIssues(parsed, "Запись не сохранена"); return false }
        val normalized = parsed.entries[0]
        entry.address = normalized.address; entry.hostnames.clear(); entry.hostnames.addAll(normalized.hostnames)
        entry.comment = comment.trim(); entry.enabled = enabled; entry.profileId = p.id; entry.source = "manual"
        store.saveEntry(entry); reloadEntries(); reloadVpnIfActive()
        dialog = null
        if (parsed.issues.isNotEmpty()) showIssues(parsed, "Запись нормализована")
        return true
    }

    fun toggleEntry(entry: HostsEntry, on: Boolean) {
        val e = copy(entry); e.enabled = on; store.saveEntry(e); reloadEntries(); reloadVpnIfActive()
    }

    fun entryMenu(entry: HostsEntry) {
        dialog = HostsDialog.Choice(entry.primaryHost(), null, listOf(
            "Редактировать" to { editEntry(entry) },
            "Дублировать" to { val c = copy(entry); c.id = 0; c.comment = (c.comment + " копия").trim(); store.saveEntry(c); reloadEntries(); dialog = null },
            "Копировать строку" to { copyLine(entry); dialog = null },
            "Удалить" to { confirmDeleteEntry(entry) }
        ))
    }

    fun copyLine(entry: HostsEntry) {
        (a.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("hosts", entry.canonicalLine())); toast("Строка скопирована")
    }

    fun confirmDeleteEntry(entry: HostsEntry) {
        dialog = HostsDialog.Confirm("Удалить запись?", entry.canonicalLine(), "Удалить") { store.deleteEntry(entry.id, profile!!.id); reloadEntries(); reloadVpnIfActive() }
    }

    fun bulkPaste() {
        val p = profile ?: return
        dialog = HostsDialog.Input("Вставить hosts-блок", null, "", "128.0.3.22 sige.ru\n0.0.0.0 ads.example.org # блокировка", true, "Добавить") { text ->
            val parsed = HostsParser.parse(text, p.id)
            if (parsed.hasErrors()) showIssues(parsed, "Импорт содержит ошибки")
            else {
                val all = store.entries(p.id).toMutableList(); all.addAll(parsed.entries); store.replaceEntries(p.id, all); reloadEntries(); reloadVpnIfActive()
                dialog = null; showIssuesIfNeeded(parsed)
            }
        }
    }

    fun rawEditor() {
        val p = profile ?: return
        dialog = HostsDialog.Input("Сырой редактор профиля", "Редактируется управляемый блок. Формат: IP, пробел, одно или несколько имён, затем необязательный # комментарий.",
            HostsParser.buildManagedBlock(store.entries(p.id)), "", true, "Проверить и сохранить") { text ->
            val parsed = HostsParser.parse(text, p.id)
            if (parsed.hasErrors()) showIssues(parsed, "Файл не сохранён")
            else { store.replaceEntries(p.id, parsed.entries); reloadEntries(); reloadVpnIfActive(); dialog = null; showIssuesIfNeeded(parsed) }
        }
    }

    // ---------------------------------------------------------------- профили hosts

    fun selectProfile(index: Int) {
        val list = store.profiles(); if (index !in list.indices) return
        profile = list[index]; store.activate(profile!!.id); reloadProfiles(); reloadEntries()
    }

    fun createProfile() {
        dialog = HostsDialog.Input("Новый профиль hosts", null, "", "Например: Дом, Работа, Разработка", false, "Создать") { name ->
            val p = store.createProfile(name); store.activate(p.id); profile = p; reloadProfiles(); reloadEntries(); dialog = null
        }
    }

    fun profileMenu() {
        val p = profile ?: return
        dialog = HostsDialog.Choice(p.name, null, listOf(
            "Переименовать" to { renameProfile() },
            "Сделать активным" to { store.activate(p.id); reloadProfiles(); dialog = null },
            "Дублировать" to { duplicateProfile(); dialog = null },
            "Удалить" to { deleteProfile() }
        ))
    }

    private fun renameProfile() {
        val p = profile ?: return
        dialog = HostsDialog.Input("Переименовать профиль", null, p.name, "Название профиля", false, "Сохранить") { name ->
            store.renameProfile(p.id, name); profile = store.activeProfile(); reloadProfiles(); dialog = null
        }
    }

    private fun duplicateProfile() {
        val p = profile ?: return
        val copy = store.createProfile(p.name + " — копия")
        val source = store.entries(p.id)
        for (e in source) { e.id = 0; e.profileId = copy.id }
        store.replaceEntries(copy.id, source); store.activate(copy.id); profile = copy; reloadProfiles(); reloadEntries()
    }

    private fun deleteProfile() {
        val p = profile ?: return
        if (HostsStore.DEFAULT_PROFILE_ID == p.id) { toast("Основной профиль удалить нельзя"); dialog = null; return }
        dialog = HostsDialog.Confirm("Удалить профиль?", "${p.name} и все его записи будут удалены.", "Удалить") {
            store.deleteProfile(p.id); profile = store.activeProfile(); reloadProfiles(); reloadEntries()
        }
    }

    // ---------------------------------------------------------------- применение

    private fun currentCandidate(): String {
        val base = if (systemText.isNotEmpty()) systemText else "127.0.0.1 localhost\n::1 localhost\n"
        return HostsParser.mergeManagedBlock(base, store.entries(profile!!.id))
    }

    private fun hash(value: String) = try { HostsRootManager.sha256(value.toByteArray(StandardCharsets.UTF_8)) } catch (_: Exception) { "—" }

    fun preview() {
        val check = validation()
        if (check.hasErrors()) { showIssues(check, "Сначала исправьте ошибки"); return }
        val current = if (systemText.isNotEmpty()) systemText else "Системный файл ещё не загружен"
        val candidate = currentCandidate()
        dialog = HostsDialog.Viewer("Предпросмотр применения", "Текущий SHA-256\n${hash(current)}\n\nНовый SHA-256\n${hash(candidate)}\n\n--- кандидат ---\n$candidate",
            action = "Экспорт" to { dialog = null; openExport(candidate) })
    }

    fun chooseApplyMode() {
        val check = validation()
        if (check.hasErrors()) { showIssues(check, "Применение заблокировано"); return }
        val c = capability
        val items = ArrayList<Pair<String, () -> Unit>>()
        if (c != null && c.root && c.magisk) items += "Systemless через Magisk · постоянно" to { applyMode("MAGISK") }
        if (c != null && c.root) items += "Root bind-mount · до перезагрузки" to { applyMode("ROOT_TEMP") }
        items += "Без root · только Hosts через локальный DNS-VPN" to { applyMode(HostsVpnService.MODE_BASIC) }
        items += "Hosts + весь трафик через один профиль Xray" to { applyMode(HostsVpnService.MODE_XRAY) }
        items += "Только экспортировать .hosts" to { applyMode("EXPORT") }
        dialog = HostsDialog.Choice("Способ применения", null, items)
    }

    private fun applyMode(mode: String) {
        if (mode == HostsVpnService.MODE_BASIC || mode == HostsVpnService.MODE_XRAY) { confirmVpn(mode); return }
        if (mode == "EXPORT") { dialog = null; openExport(currentCandidate()); return }
        dialog = HostsDialog.Confirm("Подтверждение системного изменения", "Перед применением будет создана резервная копия. Системный раздел напрямую не перемонтируется.\n\nРежим: $mode", "Применить") { runRootApply(mode) }
    }

    private fun runRootApply(mode: String) {
        val p = profile ?: return; val c = capability ?: return
        working = "Применение профиля…"
        thread(name = "HostsRootApply") {
            val candidate = try { HostsParser.mergeManagedBlock(HostsRootManager.readCurrent(c), store.entries(p.id)) } catch (_: Exception) { currentCandidate() }
            val result = if (mode == "MAGISK") HostsRootManager.applyMagisk(a, store, p.id, candidate, c) else HostsRootManager.applyTemporary(a, store, p.id, candidate, c)
            a.runOnUiThread {
                working = ""
                dialog = HostsDialog.Info(if (result.success) "Hosts применён" else "Ошибка применения",
                    result.message + (result.backup?.let { "\n\nРезервная копия: " + fileName(it.path) } ?: ""))
                if (result.success) systemText = candidate
                detect()
            }
        }
    }

    private fun fileName(path: String?): String { val i = path?.lastIndexOf('/') ?: -1; return if (path == null) "" else if (i >= 0) path.substring(i + 1) else path }

    // ---------------------------------------------------------------- VPN

    private fun confirmVpn(mode: String) {
        if (mode == HostsVpnService.MODE_XRAY && !xrayStore.configured()) {
            dialog = HostsDialog.Confirm("Профиль Xray не задан", "Сначала вставьте VLESS, VMess, Trojan, Shadowsocks-ссылку или полный Xray JSON.", "Открыть профиль") { editXrayProfile(false) }
            return
        }
        val xray = mode == HostsVpnService.MODE_XRAY
        val title = if (xray) "Hosts + Xray" else "Локальный Hosts DNS-VPN"
        val message = if (xray) "Android допускает только одно активное VPN. Весь IPv4/IPv6-трафик будет направлен через выбранный Xray-профиль, а hosts-правила будут обработаны внутри того же туннеля.\n\nКонтур проверит, что предыдущий VPN полностью отключён, и закрепит Xray за стабильной Wi-Fi или мобильной сетью. Секрет профиля хранится через Android Keystore."
        else "Android допускает только одно активное VPN. Этот режим перехватывает системные DNS-запросы A/AAAA, но приложения со встроенным DoH или прямым IP могут обходить hosts-правила."
        dialog = HostsDialog.Confirm(title, message, "Продолжить") { requestVpnPermissionAndStart(mode) }
    }

    private fun requestVpnPermissionAndStart(mode: String) {
        pendingMode = mode
        val network = VpnNetworkCoordinator.snapshot(a)
        if (network.vpnPresent && !vpn.busy) {
            dialog = HostsDialog.Confirm("Обнаружен другой VPN", "Android не разрешает двум VPN работать одновременно. Контур не может принудительно остановить VPN другого приложения.\n\nМожно открыть системные настройки либо продолжить: Контур подождёт до 15 секунд, пока предыдущий туннель полностью исчезнет.",
                "Подождать и запустить", neutral = "Настройки VPN" to { openVpnSettings() }) { prepareAndStartVpn(mode) }
            return
        }
        prepareAndStartVpn(mode)
    }

    private fun prepareAndStartVpn(mode: String) {
        pendingMode = mode
        val prepare = VpnSessionManager.consentIntent(a)
        if (prepare != null) { pendingStart = true; requestConsent(prepare) } else startVpn(mode)
    }

    fun onConsentResult(ok: Boolean) { if (ok && pendingStart) startVpn(pendingMode); pendingStart = false }

    fun openVpnSettings() {
        try { a.startActivity(VpnNetworkCoordinator.settingsIntent()) }
        catch (_: Exception) { try { a.startActivity(Intent(android.provider.Settings.ACTION_WIRELESS_SETTINGS)) } catch (_: Exception) { toast("Откройте Настройки → VPN", true) } }
    }

    fun startVpn(mode: String) {
        XrayProfilePreflight.cancel(); xrayTesting = false
        val selected = xrayStore.info()
        prefs.edit().putString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_STARTING).putBoolean("active", false).putString("mode", mode).putString("message", "Запуск $mode…")
            .putString("profileId", if (mode == HostsVpnService.MODE_XRAY) selected.id else "").putLong("changedAt", System.currentTimeMillis()).putLong("heartbeatAt", 0L).apply()
        VpnSessionManager.startHosts(a, mode)
        toast((if (mode == HostsVpnService.MODE_XRAY) "Hosts + Xray" else "Hosts BASIC") + " запускается"); poll()
    }

    fun stopVpn() {
        if (!vpn.running && !vpn.starting) return
        prefs.edit().putString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_STOPPING).putBoolean("active", false).putString("message", "Остановка VPN…").putLong("changedAt", System.currentTimeMillis()).apply()
        VpnSessionManager.stopHosts(a); toast("VPN останавливается"); poll()
    }

    private fun reloadVpnIfActive() { if (prefs.getBoolean("active", false)) VpnSessionManager.reloadHosts(a) }

    // ---------------------------------------------------------------- резервные копии

    fun showBackups() {
        val list = store.backups()
        if (list.isEmpty()) { toast("Резервных копий пока нет"); return }
        val f = SimpleDateFormat("dd.MM.yyyy HH:mm:ss", Locale.getDefault())
        dialog = HostsDialog.Choice("Резервные копии hosts", null, list.map { b -> (f.format(Date(b.timestamp)) + " · " + b.mode + " · " + b.size + " байт") to { backupActions(b) } })
    }

    private fun backupActions(b: HostsStore.Backup) {
        dialog = HostsDialog.Choice(fileName(b.path), "SHA-256: ${b.sha256}\nИсточник: ${b.sourcePath}", listOf(
            "Просмотреть" to { try { dialog = HostsDialog.Viewer("Резервная копия", readUri(Uri.fromFile(File(b.path)))) } catch (e: Exception) { error(e) } },
            "Экспортировать" to { try { val t = readUri(Uri.fromFile(File(b.path))); dialog = null; openExport(t) } catch (e: Exception) { error(e) } },
            "Восстановить через доступный root-режим" to { restoreBackup(b) }
        ))
    }

    private fun restoreBackup(b: HostsStore.Backup) {
        val c = capability
        if (c == null || !c.root) { toast("Для восстановления системного файла нужен root", true); return }
        val magisk = c.magisk
        dialog = HostsDialog.Confirm("Восстановить hosts?", "Текущий файл также будет сохранён. Режим: " + if (magisk) "Magisk" else "временный root", "Восстановить") {
            thread { val r = HostsRootManager.restoreBackup(a, store, profile!!.id, b, c, magisk); a.runOnUiThread { dialog = HostsDialog.Info(if (r.success) "Восстановлено" else "Ошибка", r.message); detect() } }
        }
    }

    // ---------------------------------------------------------------- профили Xray

    fun selectXray(index: Int) {
        val list = xrayStore.profiles(); if (index !in list.indices) return
        val chosen = list[index]; val current = xrayStore.info(); if (current.id == chosen.id) return
        val p = prefs; val mode = p.getString("mode", "") ?: ""; val runningId = p.getString("profileId", "") ?: ""
        if (vpn.starting || vpn.stopping) { toast("Дождитесь завершения текущей операции VPN"); reloadXray(); return }
        xrayStore.select(chosen.id); reloadXray()
        if (vpn.running && mode == HostsVpnService.MODE_XRAY && runningId.isNotEmpty() && runningId != chosen.id) offerXraySwitch(chosen, runningId)
    }

    private fun offerXraySwitch(chosen: XrayProfileStore.Info, runningId: String) {
        dialog = HostsDialog.Confirm("Переключить Xray-профиль?", "Сейчас VPN использует другой профиль. Туннель будет безопасно перезапущен с профилем:\n\n${chosen.type} · ${chosen.name}\n${chosen.endpoint}",
            "Переключить", onCancel = { restoreRunningXray(runningId) }) { startVpn(HostsVpnService.MODE_XRAY) }
    }

    private fun restoreRunningXray(runningId: String) { try { xrayStore.select(runningId) } catch (_: Exception) { }; reloadXray() }

    fun xrayMenu() {
        val info = xrayStore.info()
        val items = ArrayList<Pair<String, () -> Unit>>()
        items += "Добавить новый профиль" to { editXrayProfile(false) }
        if (info.configured) {
            items += "Заменить выбранный" to { editXrayProfile(true) }
            items += "Переименовать" to { renameXray() }
            items += "Удалить выбранный" to { deleteXray() }
        }
        dialog = HostsDialog.Choice(if (info.configured) info.name else "Профили Xray",
            if (info.configured) "${info.type} · ${info.endpoint}\n\nСекреты каждого профиля зашифрованы Android Keystore." else "Можно хранить несколько профилей и быстро выбирать их из списка.", items)
    }

    fun editXrayProfile(replace: Boolean) {
        val selected = xrayStore.info()
        dialog = HostsDialog.Input(if (replace) "Заменить выбранный профиль" else "Добавить профиль Xray", "Поле очищается после сохранения. UUID, пароль и ключи не выводятся в журнал.",
            "", "vless://…  vmess://…  trojan://…  ss://…  или { Xray JSON }", true, "Проверить и сохранить") { value ->
            try {
                val text = value.trim(); if (text.isEmpty()) throw IllegalArgumentException("Вставьте профиль")
                val p = prefs; val runningId = p.getString("profileId", "") ?: ""
                val xrayRunning = vpn.running && p.getString("mode", "") == HostsVpnService.MODE_XRAY
                val info = if (replace) xrayStore.replace(selected.id, text) else xrayStore.add(text)
                dialog = null; reloadXray()
                if (replace && xrayRunning && runningId == info.id) { toast("Профиль обновлён · VPN перезапускается"); startVpn(HostsVpnService.MODE_XRAY) }
                else if (!replace && xrayRunning && runningId.isNotEmpty() && runningId != info.id) offerXraySwitch(info, runningId)
                else dialog = HostsDialog.Info(if (replace) "Профиль заменён" else "Профиль добавлен",
                    info.type + " · " + info.name + (if (info.endpoint.isNotEmpty()) "\nСервер: ${info.endpoint}" else "") + "\n\nСекрет зашифрован Android Keystore.")
            } catch (e: Exception) { error(e) }
        }
    }

    private fun renameXray() {
        val info = xrayStore.info(); if (!info.configured) return
        dialog = HostsDialog.Input("Переименовать Xray-профиль", null, info.name, "Название профиля", false, "Сохранить") { name ->
            try {
                val clean = name.trim(); xrayStore.rename(info.id, clean)
                if (info.id == prefs.getString("profileId", "")) prefs.edit().putString("profile", clean).apply()
                reloadXray(); dialog = null
            } catch (e: Exception) { error(e) }
        }
    }

    private fun deleteXray() {
        val info = xrayStore.info(); if (!info.configured) return
        val running = vpn.running && prefs.getString("mode", "") == HostsVpnService.MODE_XRAY && info.id == prefs.getString("profileId", "")
        if (running) { dialog = HostsDialog.Info("Профиль используется VPN", "Сначала отключите VPN или переключитесь на другой профиль."); return }
        dialog = HostsDialog.Confirm("Удалить профиль Xray?", "${info.type} · ${info.name}\n${info.endpoint}", "Удалить") { xrayStore.delete(info.id); reloadXray() }
    }

    private fun xrayOverrides(): Map<String, List<InetAddress>> {
        val map = LinkedHashMap<String, MutableList<InetAddress>>()
        try {
            for (e in store.entries(profile!!.id)) {
                if (!e.enabled) continue
                val address = InetAddress.getByName(e.address)
                for (host in e.hostnames) map.getOrPut(host) { ArrayList() }.add(address)
            }
        } catch (e: Exception) { throw IllegalArgumentException("Ошибка hosts: " + e.message) }
        return map
    }

    fun testXray() {
        if (vpn.busy) { toast("Сначала отключите VPN"); return }
        if (xrayTesting || XrayProfilePreflight.isRunning()) { toast("Проверка профиля уже выполняется"); return }
        if (!xrayStore.configured()) { editXrayProfile(false); return }
        xrayTesting = true; working = "Предпроверка Xray-профиля…"
        val selected = xrayStore.info()
        thread(name = "ContourScopeXrayPreflightLauncher") {
            try {
                val config = XrayConfigBuilder.build(xrayStore.raw(selected.id), xrayOverrides())
                VpnDiagnostics.log(a, "XRAY_PREFLIGHT_START", "${config.profileType}, endpoint=${config.endpoint}, ${config.transportSummary}")
                val result = XrayProfilePreflight.check(config.endpoint)
                VpnDiagnostics.log(a, "XRAY_PREFLIGHT_OK", "endpoint=${result.host}:${result.port}, tcpDelay=${result.delayMs}ms")
                a.runOnUiThread {
                    xrayTesting = false; working = ""
                    dialog = HostsDialog.Info("Сервер доступен", "${config.profileType} · ${config.profileName}\nСервер: ${config.endpoint}\nПараметры: ${config.transportSummary}\nTCP-задержка: ${result.delayMs} мс\n\nЭто безопасная предпроверка адреса и порта без запуска libv2ray. Полная проверка VLESS/Reality/gRPC выполняется при запуске VPN.")
                }
            } catch (e: Exception) {
                VpnDiagnostics.log(a, "XRAY_PREFLIGHT_FAILED", e.message ?: e.toString())
                a.runOnUiThread { xrayTesting = false; working = ""; error(e) }
            }
        }
    }

    fun showDiagnostics() {
        val p = prefs
        fun ago(key: String): String { val t = p.getLong(key, 0L); return if (t <= 0L) "нет" else ((System.currentTimeMillis() - t) / 1000L).toString() + " сек. назад" }
        val network = VpnNetworkCoordinator.snapshot(a)
        val header = "Состояние: ${p.getString(HostsVpnService.KEY_STATE, HostsVpnService.STATE_OFF)}\nАктивен: ${p.getBoolean("active", false)}\nРежим: ${p.getString("mode", "")}\nПрофиль: ${p.getString("profile", "")}\n" +
            "Сервер: ${p.getString("endpoint", "")}\nCore: ${p.getString("coreVersion", "")}\nHeartbeat: ${ago("heartbeatAt")}\nVPN-сетей Android: ${network.vpnCount}\nБазовая сеть: ${network.description}\nСтатус: ${p.getString("message", "")}\n\n"
        dialog = HostsDialog.Viewer("Диагностика Hosts + Xray", header + VpnDiagnostics.read(a), neutral = "Настройки VPN" to { openVpnSettings() })
    }

    // ---------------------------------------------------------------- мелочи

    private fun copy(s: HostsEntry): HostsEntry {
        val e = HostsEntry(); e.id = s.id; e.profileId = s.profileId; e.position = s.position; e.enabled = s.enabled; e.address = s.address
        e.hostnames.addAll(s.hostnames); e.comment = s.comment; e.source = s.source; return e
    }

    private fun toast(text: String, long: Boolean = false) = Toast.makeText(a, text, if (long) Toast.LENGTH_LONG else Toast.LENGTH_SHORT).show()
    private fun error(e: Exception) = toast(e.message ?: e.toString(), true)
}
