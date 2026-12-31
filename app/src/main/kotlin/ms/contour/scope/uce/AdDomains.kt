package ms.contour.scope.uce

import ms.contour.scope.vpn.TlsHandshake
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import java.util.UUID

/**
 * Что считать рекламой и слежкой. Список вшит в приложение и не обновляется из сети: он только подсказывает,
 * а блокирует то, что пользователь отметил сам. Нужные приложению службы (видео, вход, push) блокировать не предлагается.
 */
object AdDomains {
    enum class Kind(val title: String) { AD("Реклама"), TRACK("Слежка и аналитика") }

    private val ads = setOf(
        "doubleclick.net", "googlesyndication.com", "googleadservices.com", "adservice.google.com", "admob.com", "adsense.com",
        "adnxs.com", "adsrvr.org", "advertising.com", "criteo.com", "criteo.net", "taboola.com", "outbrain.com", "rubiconproject.com",
        "pubmatic.com", "openx.net", "smartadserver.com", "casalemedia.com", "33across.com", "amazon-adsystem.com", "moatads.com",
        "adcolony.com", "applovin.com", "applvn.com", "unityads.unity3d.com", "ads.unity3d.com", "ironsrc.com", "supersonicads.com",
        "vungle.com", "chartboost.com", "inmobi.com", "mintegral.com", "startapp.com", "tapjoy.com", "fyber.com", "smaato.net",
        "mopub.com", "an.facebook.com", "ads.twitter.com", "ads-api.twitter.com", "ads.tiktok.com", "ads.snapchat.com",
        "ads.linkedin.com", "ads.pinterest.com", "ads.reddit.com", "ads.msn.com", "an.yandex.ru", "yandexadexchange.net",
        "adfox.ru", "adriver.ru", "ad.mail.ru", "mytarget.ru"
    )
    /** Только явно известные рекламные сети, без эвристики и общей аналитики. */
    private val sortedAds = ads.sorted()
    fun knownAdRoots(): List<String> = sortedAds

    private val trackers = setOf(
        "google-analytics.com", "googletagmanager.com", "googletagservices.com", "app-measurement.com", "crashlytics.com",
        "appsflyer.com", "adjust.com", "adjust.io", "branch.io", "kochava.com", "singular.net", "mixpanel.com", "amplitude.com",
        "segment.io", "segment.com", "sentry.io", "bugsnag.com", "hotjar.com", "scorecardresearch.com", "quantserve.com",
        "demdex.net", "krxd.net", "bluekai.com", "flurry.com", "analytics.twitter.com", "analytics.tiktok.com", "bat.bing.com",
        "mc.yandex.ru", "appmetrica.yandex.ru", "appmetrica.yandex.net", "counter.yadro.ru", "top.mail.ru", "ct.pinterest.com", "tr.snapchat.com"
    )
    /** Без этих служб приложение не работает: видео, вход, push, картинки. Блокировать их не предлагается. */
    private val essential = setOf(
        "googlevideo.com", "youtube.com", "ytimg.com", "ggpht.com", "gstatic.com", "googleapis.com", "google.com", "gvt1.com", "gvt2.com",
        "googleusercontent.com", "android.com", "whatsapp.net", "whatsapp.com", "fbcdn.net", "facebook.com", "instagram.com", "cdninstagram.com",
        "telegram.org", "t.me", "openai.com", "chatgpt.com", "oaistatic.com", "anthropic.com", "claude.ai", "vk.com", "userapi.com", "yandex.ru",
        "yandex.net", "microsoft.com", "live.com", "apple.com", "icloud.com", "amazonaws.com", "cloudfront.net", "akamaihd.net", "cloudflare.com"
    )
    /** Слова в названии узла, по которым он похож на рекламный или следящий. */
    private val adWords = setOf("ads", "adserver", "adservice", "adservices", "adsystem", "adx", "advert", "adverts", "advertising", "banner", "banners", "doubleclick", "pagead")
    private val trackWords = setOf("tracking", "tracker", "telemetry", "analytics", "metrics", "metrika", "beacon", "stats")

    internal fun inside(host: String, set: Set<String>): Boolean {
        if (host in set) return true
        if (ProxyClient.isIpLiteral(host)) return false
        var index = host.indexOf('.')
        while (index >= 0) {
            if (host.substring(index + 1) in set) return true
            index = host.indexOf('.', index + 1)
        }
        return false
    }

    fun normalize(raw: String): String? {
        val host = raw.trim().lowercase().trimEnd('.')
        if (host.length !in 3..253 || '.' !in host) return null
        if (host.all { it.isDigit() || it == '.' } || ':' in host) return null
        return host.takeIf { it.all { c -> c in 'a'..'z' || c.isDigit() || c == '.' || c == '-' || c == '_' } }
    }

    /** Без них приложение ломается: блокировка не предлагается. */
    fun essential(host: String) = inside(host, essential) && !inside(host, ads) && !inside(host, trackers)

    fun classify(host: String): Kind? {
        if (inside(host, ads)) return Kind.AD
        if (inside(host, trackers)) return Kind.TRACK
        if (essential(host)) return null
        val labels = host.split('.').dropLast(2).flatMap { it.split('-') }.map { it.trimEnd { c -> c.isDigit() } }
        return when {
            labels.any { it in adWords } -> Kind.AD
            labels.any { it in trackWords } -> Kind.TRACK
            else -> null
        }
    }
}

/** A new membership/reset gets a different persisted identity even if the package name is reused. */
data class AppAdScope(val pkg: String, val epoch: String) {
    companion object {
        fun newEpoch(): String = UUID.randomUUID().toString()
        fun validEpoch(value: String) = value == "legacy" || value.length == 36 &&
            runCatching { UUID.fromString(value).toString() == value }.getOrDefault(false)
    }
}

/** Private journal. Network callbacks only update bounded memory; JSON and disk I/O are serialized off the UI/network path. */
object AppDomains {
    data class Seen(val host: String, val count: Int, val lastAt: Long)
    private const val LIMIT = 300
    private const val IP_LIMIT = 120
    private const val SCOPE_LIMIT = 96
    private const val SAVE_EVERY_MS = 15_000L
    private val lock = Any()
    private class Log {
        // Access order gives O(1) eviction, no whole-map scan or regex allocations per observation.
        private val names = LinkedHashMap<String, Seen>(16, 0.75f, true)
        private val ips = LinkedHashMap<String, Seen>(16, 0.75f, true)
        fun put(host: String, count: Int, at: Long, accumulate: Boolean) {
            val numeric = ProxyClient.isIpLiteral(host)
            val map = if (numeric) ips else names
            val old = map[host]
            val next = if (!accumulate || old == null) count else (old.count.toLong() + count).coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
            map[host] = Seen(host, next, at)
            val limit = if (numeric) IP_LIMIT else LIMIT
            if (map.size > limit) map.remove(map.keys.first())
        }
        fun rows() = names.values.toList() + ips.values.toList()
    }
    private val perScope = LinkedHashMap<AppAdScope, Log>(16, 0.75f, true)
    private val retired = LinkedHashSet<AppAdScope>()
    private val io = Executors.newSingleThreadScheduledExecutor { task -> Thread(task, "ContourAdJournal").apply { isDaemon = true } }
    @Volatile private var file: java.io.File? = null
    private var revision = 0L
    private var saved = 0L
    private var scheduled: ScheduledFuture<*>? = null

    /** Call on IO (or service worker); new scope file intentionally does not mix old package-only observations. */
    @Synchronized fun attach(context: android.content.Context) {
        if (file != null) return
        val target = java.io.File(context.applicationContext.noBackupFilesDir, "app_domains_by_scope.json")
        val loaded = LinkedHashMap<AppAdScope, Log>()
        runCatching {
            val root = org.json.JSONArray(target.takeIf { it.isFile && it.length() < 8_000_000 }?.readText() ?: "[]")
            for (i in 0 until minOf(root.length(), SCOPE_LIMIT)) {
                val item = root.getJSONObject(i)
                val pkg = item.getString("pkg")
                val epoch = item.getString("epoch")
                if (pkg.isEmpty() || !AppAdScope.validEpoch(epoch)) continue
                val rows = item.getJSONArray("rows")
                val log = Log()
                for (j in 0 until minOf(rows.length(), LIMIT + IP_LIMIT)) {
                    val row = rows.getJSONArray(j)
                    val host = normalizeEndpoint(row.getString(0)) ?: continue
                    log.put(host, row.getInt(1).coerceAtLeast(1), row.getLong(2), false)
                }
                loaded[AppAdScope(pkg, epoch)] = log
            }
        }
        synchronized(lock) {
            loaded.forEach { (scope, log) -> if (scope !in retired) perScope.putIfAbsent(scope, log) }
            trimLocked()
            file = target
            scheduleLocked(false)
        }
    }

    internal fun normalizeEndpoint(raw: String): String? =
        AdDomains.normalize(raw) ?: numericEndpoint(raw)

    private fun numericEndpoint(raw: String): String? {
        if (raw.length !in 2..45 || raw != raw.trim()) return null
        if (':' in raw) {
            if (!raw.all { it in "abcdefABCDEF0123456789:." }) return null
            return raw.takeIf { runCatching { java.net.InetAddress.getByName(it) is java.net.Inet6Address }.getOrDefault(false) }
        }
        val octets = raw.split('.')
        return raw.takeIf { octets.size == 4 && octets.all { part -> part.length in 1..3 && part.all(Char::isDigit) && (part.toIntOrNull() ?: -1) in 0..255 } }
    }

    private fun trimLocked() {
        while (perScope.size > SCOPE_LIMIT) perScope.remove(perScope.keys.first())
    }

    private fun scheduleLocked(immediate: Boolean) {
        if (file == null || saved == revision) return
        if (scheduled?.isDone == false) {
            if (!immediate) return
            scheduled?.cancel(false)
        }
        scheduled = io.schedule({
            synchronized(lock) { scheduled = null }
            flush()
        }, if (immediate) 0L else SAVE_EVERY_MS, TimeUnit.MILLISECONDS)
    }

    fun record(scope: AppAdScope?, host: String, now: Long = System.currentTimeMillis()) {
        if (scope == null) return
        val name = normalizeEndpoint(host) ?: return
        synchronized(lock) {
            if (scope in retired) return
            perScope.getOrPut(scope) { Log() }.put(name, 1, now, true)
            AppAdQuickEvidence.observe(scope, name)
            trimLocked()
            revision++
            scheduleLocked(false)
        }
    }

    fun onHello(h: TlsHandshake, scope: AppAdScope?) {
        AdDomains.normalize(h.fingerprint.verifiedClearName)?.let { record(scope, it) }
    }

    /** Sorted on the background caller, not under the journal lock. */
    fun snapshot(scope: AppAdScope?): List<Seen> =
        synchronized(lock) { scope?.let { perScope[it]?.rows() }.orEmpty() }.sortedByDescending { it.count }

    fun clear(scope: AppAdScope?) {
        if (scope == null) return
        synchronized(lock) { perScope.remove(scope); revision++; scheduleLocked(true) }
    }
    fun retire(scopes: Set<AppAdScope>) {
        if (scopes.isEmpty()) return
        synchronized(lock) {
            retired += scopes
            while (retired.size > 1024) retired.remove(retired.first())
            scopes.forEach { perScope.remove(it) }
            revision++; scheduleLocked(true)
        }
    }
    fun clearAll() { synchronized(lock) { perScope.clear(); revision++; scheduleLocked(true) } }
    internal fun clearMemoryForTest() {
        synchronized(this) { synchronized(lock) {
            scheduled?.cancel(false); scheduled = null; perScope.clear(); retired.clear(); file = null; revision = 0; saved = 0
        } }
    }
    internal fun reloadForTest(context: android.content.Context) = attach(context)

    /** Explicit service-stop/test flush, never invoked by a tap or packet callback. */
    @Synchronized fun flush() {
        val snapshot = synchronized(lock) {
            val target = file ?: return
            if (saved == revision) return
            Triple(target, revision, perScope.map { (scope, log) -> scope to log.rows() })
        }
        val (target, version, items) = snapshot
        val done = runCatching {
            val root = org.json.JSONArray()
            items.forEach { (scope, rows) ->
                val data = org.json.JSONArray()
                rows.forEach { data.put(org.json.JSONArray().put(it.host).put(it.count).put(it.lastAt)) }
                if (data.length() > 0) root.put(org.json.JSONObject().put("pkg", scope.pkg).put("epoch", scope.epoch).put("rows", data))
            }
            val temp = java.io.File(target.parentFile, target.name + ".tmp")
            temp.writeText(root.toString())
            check(temp.renameTo(target)) { "Не удалось сохранить узлы приложений" }
        }.isSuccess
        synchronized(lock) {
            if (done) saved = version
            scheduleLocked(false)
        }
    }
}
