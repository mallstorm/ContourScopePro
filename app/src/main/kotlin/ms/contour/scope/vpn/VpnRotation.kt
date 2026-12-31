package ms.contour.scope.vpn

import android.content.Context
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.PeriodicWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.sync.Mutex
import ms.contour.scope.vpn.session.VpnOwner
import ms.contour.scope.vpn.session.VpnPhase
import ms.contour.scope.vpn.session.VpnSessionManager
import org.json.JSONArray
import org.json.JSONObject
import ms.contour.scope.HostsVpnService
import ms.contour.scope.XrayProfileStore
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.TimeUnit

/**
 * Плавающая ротация серверов. Пул до 10 серверов проверяется на отклик; медленные и недоступные
 * выпадают из списка, вернувшиеся в норму возвращаются. Раз в выбранный срок VPN переезжает на
 * следующий хороший сервер (по возможности в другой стране) горячей заменой ядра Xray: туннель
 * телефона не пересоздаётся. Если текущий сервер ухудшился, переезд происходит сразу.
 */
object VpnRotation {
    private const val PREFS = "vpn_rotation"
    private const val WORK = "contour_vpn_rotation"
    const val MAX_POOL = 10
    val INTERVALS = listOf(30, 60, 120, 360)
    private const val MIN_GAP_MS = 5 * 60_000L
    private const val FAILS_TO_DROP = 3
    private val tickLock = Mutex()
    private val receipts = RotationReceipt()

    /** Report this exact operation after testing; old acknowledgements cannot finish a new request. */
    @JvmStatic fun isRequested(id: Long, from: String, to: String) = receipts.matches(id, from, to)
    @JvmStatic fun acknowledge(id: Long, verified: Boolean, message: String) {
        receipts.finish(id, RotationReceipt.Result(verified, message))
    }
    @JvmStatic fun confirm(id: Long, message: String, commit: Runnable): Boolean =
        receipts.finish(id, RotationReceipt.Result(true, message)) { commit.run() }

    @JvmStatic fun controlTargets(context: Context, overrides: Collection<String>): Array<String> =
        rotationControlTargets(VpnSettings.splitRules(context).filter { it.second }.map { it.first }, overrides + VpnSettings.blockedHosts(context))

    class Stat(val id: String, var ema: Double = -1.0, var last: Long = -1, var fails: Int = 0, var dropped: Boolean = false, var usedAt: Long = 0, var checkedAt: Long = 0)
    class Event(val time: Long, val text: String)

    private fun p(c: Context) = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
    fun enabled(c: Context) = p(c).getBoolean("enabled", false)
    fun intervalMin(c: Context) = p(c).getInt("interval", 60)
    fun pool(c: Context): List<String> = p(c).getString("pool", "")!!.split(',').filter { it.isNotBlank() }.take(MAX_POOL)
    fun nextAt(c: Context) = p(c).getLong("nextAt", 0L)
    fun lastSwitchAt(c: Context) = p(c).getLong("lastSwitch", 0L)

    fun setEnabled(c: Context, v: Boolean) {
        p(c).edit().putBoolean("enabled", v).putLong("nextAt", if (v) System.currentTimeMillis() + intervalMin(c) * 60_000L else 0L).apply()
        schedule(c)
        if (v) log(c, "Ротация включена")
    }
    fun setInterval(c: Context, min: Int) { p(c).edit().putInt("interval", min).putLong("nextAt", System.currentTimeMillis() + min * 60_000L).apply() }
    fun setPool(c: Context, ids: List<String>) { p(c).edit().putString("pool", ids.take(MAX_POOL).joinToString(",")).apply() }

    fun schedule(c: Context) {
        val wm = WorkManager.getInstance(c)
        if (enabled(c)) wm.enqueueUniquePeriodicWork(WORK, ExistingPeriodicWorkPolicy.UPDATE, PeriodicWorkRequestBuilder<RotationWorker>(15, TimeUnit.MINUTES).build())
        else wm.cancelUniqueWork(WORK)
    }

    // ---------- состояние ----------
    fun stats(c: Context): Map<String, Stat> {
        val o = try { JSONObject(p(c).getString("stats", "{}")) } catch (e: Exception) { JSONObject() }
        val map = LinkedHashMap<String, Stat>()
        for (k in o.keys()) { val s = o.getJSONObject(k); map[k] = Stat(k, s.optDouble("ema", -1.0), s.optLong("last", -1), s.optInt("fails"), s.optBoolean("dropped"), s.optLong("usedAt"), s.optLong("checkedAt")) }
        return map
    }
    private fun saveStats(c: Context, m: Map<String, Stat>) {
        val o = JSONObject()
        m.values.forEach { o.put(it.id, JSONObject().put("ema", it.ema).put("last", it.last).put("fails", it.fails).put("dropped", it.dropped).put("usedAt", it.usedAt).put("checkedAt", it.checkedAt)) }
        p(c).edit().putString("stats", o.toString()).apply()
    }
    fun events(c: Context): List<Event> {
        val a = try { JSONArray(p(c).getString("events", "[]")) } catch (e: Exception) { JSONArray() }
        return (0 until a.length()).map { Event(a.getJSONObject(it).optLong("t"), a.getJSONObject(it).optString("m")) }
    }
    private fun log(c: Context, text: String) {
        val a = JSONArray(); a.put(JSONObject().put("t", System.currentTimeMillis()).put("m", text))
        val old = try { JSONArray(p(c).getString("events", "[]")) } catch (e: Exception) { JSONArray() }
        for (i in 0 until minOf(old.length(), 19)) a.put(old.get(i))
        p(c).edit().putString("events", a.toString()).apply()
    }

    private fun running(c: Context): Pair<Boolean, String> {
        val s = c.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
        val on = s.getString(HostsVpnService.KEY_STATE, "") == HostsVpnService.STATE_ACTIVE && s.getString("mode", "") == HostsVpnService.MODE_XRAY
        return on to s.getString("profileId", "").orEmpty()
    }

    /** Manual and scheduled changes share the same exact service receipt and rollback path. */
    internal suspend fun switchActive(c: Context, to: String): RotationReceipt.Result = withContext(Dispatchers.IO) {
        fun refused(message: String) = RotationReceipt.Result(false, message)
        val (on, from) = running(c)
        val slot = VpnSessionManager.state.value
        if (!on || from.isBlank() || VpnSettings.directMode(c) || slot.owner != VpnOwner.HOSTS_XRAY ||
            slot.phase != VpnPhase.ACTIVE) return@withContext refused("Смена доступна только при работающем Xray. При ошибке сначала отключите VPN.")
        val store = XrayProfileStore(c)
        if (to == from) return@withContext RotationReceipt.Result(true, "Этот профиль уже работает")
        if (!store.info(to).configured || store.isErrorPlaceholder(to))
            return@withContext refused("Выбранный профиль недоступен")
        val request = receipts.open(from, to) ?: return@withContext refused("Другая смена сервера уже проверяется")
        try {
            val dispatched = runCatching { VpnSessionManager.rotateHostsXray(c, slot.request, request.id, from, to) }.getOrDefault(false)
            if (!dispatched) return@withContext refused("Смена не запущена: владелец VPN изменился")
            withTimeoutOrNull(45_000L) { request.result.await() }
                ?: refused("Подтверждение нового профиля не получено; проверьте журнал VPN")
        } finally { receipts.discard(request.id) }
    }

    /** Один проход: замер пула, пересборка списка, при необходимости смена сервера. */
    suspend fun tick(c: Context, force: Boolean = false): String = withContext(Dispatchers.IO) {
        if (!tickLock.tryLock()) return@withContext "Проверка ротации уже выполняется"
        try { tickLocked(c, force) } finally { tickLock.unlock() }
    }

    private suspend fun tickLocked(c: Context, force: Boolean): String {
        val store = XrayProfileStore(c)
        val all = store.profiles().associateBy { it.id }
        val ids = pool(c).filter { all[it]?.configured == true && !store.isErrorPlaceholder(it) }
        if (ids.size < 2) return "В пуле нужно минимум 2 сервера"
        val stats = stats(c).filterKeys { it in ids }.toMutableMap()
        val now = System.currentTimeMillis()
        coroutineScope {
            ids.map { id -> async { id to probe(all.getValue(id).endpoint) } }.awaitAll()
        }.forEach { (id, ms) ->
            val s = stats.getOrPut(id) { Stat(id) }
            s.checkedAt = now; s.last = ms
            if (ms < 0) s.fails++ else { s.fails = 0; s.ema = if (s.ema < 0) ms.toDouble() else s.ema * 0.6 + ms * 0.4 }
        }
        // Выпадение и возврат: гистерезис, чтобы список не мигал.
        val live = stats.values.filter { it.ema >= 0 && it.fails == 0 }
        val best = live.minOfOrNull { it.ema } ?: -1.0
        for (s in stats.values) {
            val bad = s.fails >= FAILS_TO_DROP || (best >= 0 && s.ema > maxOf(best * 2.5, 400.0) && s.fails == 0)
            val good = s.fails == 0 && s.ema >= 0 && (best < 0 || s.ema <= best * 1.5 + 50)
            if (!s.dropped && bad) { s.dropped = true; log(c, "Исключён: ${all[s.id]?.name.orEmpty().ifEmpty { s.id }} (${if (s.fails >= FAILS_TO_DROP) "не отвечает" else "отклик ${s.ema.toInt()} мс"})") }
            else if (s.dropped && good) { s.dropped = false; log(c, "Вернулся в список: ${all[s.id]?.name.orEmpty().ifEmpty { s.id }} (${s.ema.toInt()} мс)") }
        }
        saveStats(c, stats)

        val (on, currentId) = running(c)
        val slot = VpnSessionManager.state.value
        if (!on || currentId.isBlank() || slot.owner != VpnOwner.HOSTS_XRAY || slot.phase != VpnPhase.ACTIVE)
            return "TCP пула проверен. Общий Xray через сервер не активен"
        val healthy = stats.values.filter { !it.dropped && it.ema >= 0 && it.fails == 0 }.sortedBy { it.ema }
        if (healthy.isEmpty()) return "Ни один TCP-порт в пуле не прошёл проверку"
        val cur = stats[currentId]
        val lastSwitch = lastSwitchAt(c)
        val currentBad = cur != null && (cur.dropped || cur.fails > 0)
        val due = force || now >= nextAt(c)
        if (!due && !(currentBad && now - lastSwitch > MIN_GAP_MS)) return "TCP проверен. Смена пока не требуется"

        val curCountry = Countries.of(all[currentId]?.name.orEmpty(), all[currentId]?.endpoint.orEmpty())
        val candidates = healthy.filter { it.id != currentId }.take(5)
        if (candidates.isEmpty()) return "Нет другого кандидата с доступным TCP-портом"
        // Предпочитаем другую страну, затем тот, что давно не использовался.
        val pick = candidates.sortedWith(compareBy<Stat>({ if (Countries.of(all[it.id]?.name.orEmpty(), all[it.id]?.endpoint.orEmpty()) == curCountry && curCountry != "") 1 else 0 }, { it.usedAt }, { it.ema })).first()
        val name = all.getValue(pick.id).name.ifEmpty { all.getValue(pick.id).endpoint }
        val request = receipts.open(currentId, pick.id) ?: return "Смена уже проверяется"
        try {
            val dispatched = try {
                VpnSessionManager.rotateHostsXray(c, slot.request, request.id, request.from, request.to)
            } catch (_: RuntimeException) { false }
            if (!dispatched) return "Смена не запущена: общий профиль Xray больше не владеет активным VPN"
            log(c, "Кандидат: $name · TCP ${pick.ema.toInt()} мс · ждём подтверждения Xray")
            val reply = withTimeoutOrNull(45_000L) { request.result.await() }
            if (reply?.verified != true) {
                val reason = reply?.message ?: "Подтверждение смены от Xray не получено"
                p(c).edit().putLong("nextAt", System.currentTimeMillis() + MIN_GAP_MS).apply()
                log(c, reason)
                return reason
            }
            val confirmedAt = System.currentTimeMillis()
            pick.usedAt = confirmedAt
            saveStats(c, stats)
            val jitter = (intervalMin(c) * 60_000L * (0.9 + Math.random() * 0.2)).toLong()
            p(c).edit().putLong("nextAt", confirmedAt + jitter).putLong("lastSwitch", confirmedAt).apply()
            log(c, (if (currentBad) "Аварийная смена подтверждена: " else "Смена подтверждена: ") + reply.message)
            return reply.message
        } finally {
            receipts.discard(request.id)
        }
    }

    private fun probe(endpoint: String): Long {
        val host = endpoint.substringBeforeLast(':', "").removeSurrounding("[", "]")
        val port = endpoint.substringAfterLast(':', "").toIntOrNull() ?: return -1
        if (host.isBlank() || port !in 1..65535) return -1
        val samples = ArrayList<Long>()
        repeat(3) {
            try {
                val t0 = System.nanoTime()
                Socket().use { it.connect(InetSocketAddress(host, port), 3000) }
                samples += (System.nanoTime() - t0) / 1_000_000
            } catch (e: Exception) { }
        }
        return if (samples.isEmpty()) -1 else samples.sorted()[samples.size / 2]
    }
}

class RotationWorker(c: Context, params: WorkerParameters) : CoroutineWorker(c, params) {
    override suspend fun doWork(): Result {
        if (!VpnRotation.enabled(applicationContext)) return Result.success()
        try { VpnRotation.tick(applicationContext) } catch (e: CancellationException) { throw e } catch (_: Exception) { }
        return Result.success()
    }
}

/** Страна сервера по флагу-эмодзи, названию или домену. */
object Countries {
    private val names = listOf(
        "AT" to listOf("austria", "австри", "wien", "vienna"), "DE" to listOf("germany", "герман", "frankfurt", "berlin", "deutsch"),
        "NL" to listOf("netherlands", "нидерланд", "голланд", "amsterdam"), "FR" to listOf("france", "франци", "paris"),
        "GB" to listOf("united kingdom", "британи", "england", "london", "англи"), "US" to listOf("united states", "usa", "сша", "америк"),
        "FI" to listOf("finland", "финлянд", "helsinki"), "SE" to listOf("sweden", "швеци", "stockholm"), "PL" to listOf("poland", "польш", "warsaw"),
        "CH" to listOf("switzerland", "швейцар", "zurich"), "TR" to listOf("turkey", "турци", "istanbul"), "KZ" to listOf("kazakhstan", "казахстан"),
        "RU" to listOf("russia", "росси"), "JP" to listOf("japan", "япони", "tokyo"), "SG" to listOf("singapore", "сингапур"),
        "CZ" to listOf("czech", "чехи", "prague"), "RO" to listOf("romania", "румын"), "LV" to listOf("latvia", "латви"),
        "LT" to listOf("lithuania", "литв"), "EE" to listOf("estonia", "эстон"), "ES" to listOf("spain", "испани"), "IT" to listOf("italy", "итали"),
        "CA" to listOf("canada", "канад"), "AM" to listOf("armenia", "армени"), "GE" to listOf("georgia", "грузи"), "AE" to listOf("emirates", "эмират", "dubai"))
    private val tld = mapOf("at" to "AT", "de" to "DE", "nl" to "NL", "fr" to "FR", "uk" to "GB", "fi" to "FI", "se" to "SE", "pl" to "PL", "ch" to "CH", "tr" to "TR", "kz" to "KZ", "jp" to "JP", "sg" to "SG", "cz" to "CZ")

    fun of(name: String, endpoint: String): String {
        val cps = name.codePoints().toArray()
        for (i in 0 until cps.size - 1) if (cps[i] in 0x1F1E6..0x1F1FF && cps[i + 1] in 0x1F1E6..0x1F1FF)
            return "" + ('A' + (cps[i] - 0x1F1E6)) + ('A' + (cps[i + 1] - 0x1F1E6))
        val n = name.lowercase()
        names.firstOrNull { (_, keys) -> keys.any { n.contains(it) } }?.let { return it.first }
        Regex("(^|[^a-z])(at|de|nl|fr|uk|us|fi|se|pl|ch|tr|kz|ru|jp|sg|cz)([^a-z]|$)").find(n)?.let { return it.groupValues[2].uppercase().let { c -> if (c == "UK") "GB" else c } }
        return tld[endpoint.substringBeforeLast(':').substringAfterLast('.').lowercase()] ?: ""
    }

    fun flag(code: String): String = if (code.length != 2) "🌐" else String(Character.toChars(0x1F1E6 + (code[0] - 'A'))) + String(Character.toChars(0x1F1E6 + (code[1] - 'A')))
}
