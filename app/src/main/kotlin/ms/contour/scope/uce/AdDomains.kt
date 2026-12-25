package ms.contour.scope.uce

import ms.contour.scope.vpn.TlsHandshake
import java.util.concurrent.ConcurrentHashMap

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

    private fun inside(host: String, set: Set<String>) = set.any { host == it || host.endsWith(".$it") }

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

/**
 * Узлы, к которым приложения карточек обращались через туннель (по имени в TLS-соединении).
 * Список хранится в закрытой папке приложения вне резервных копий: перезапуск не стирает то, что уже накопилось.
 */
object AppDomains {
    class Seen(val host: String, var count: Int, var lastAt: Long)
    private const val LIMIT = 300
    private const val SAVE_EVERY_MS = 15_000L
    private val perCard = ConcurrentHashMap<String, LinkedHashMap<String, Seen>>()
    @Volatile private var file: java.io.File? = null
    @Volatile private var dirty = false
    @Volatile private var savedAt = 0L

    /** Подключает файл и один раз читает сохранённое; повторные вызовы ничего не делают. */
    @Synchronized fun attach(context: android.content.Context) {
        if (file != null) return
        val target = java.io.File(context.applicationContext.noBackupFilesDir, "app_domains.json")
        file = target
        runCatching {
            val root = org.json.JSONObject(target.takeIf { it.isFile && it.length() < 2_000_000 }?.readText() ?: return)
            root.keys().forEach { card ->
                val list = root.getJSONArray(card)
                val map = LinkedHashMap<String, Seen>()
                for (i in 0 until minOf(list.length(), LIMIT)) {
                    val row = list.getJSONArray(i)
                    val host = AdDomains.normalize(row.getString(0)) ?: continue
                    map[host] = Seen(host, row.getInt(1).coerceAtLeast(1), row.getLong(2))
                }
                if (map.isNotEmpty()) perCard.putIfAbsent(card, map)
            }
        }
    }

    fun record(cards: List<String>?, host: String, now: Long = System.currentTimeMillis()) {
        if (cards.isNullOrEmpty()) return
        val name = AdDomains.normalize(host) ?: return
        cards.forEach { card ->
            val map = perCard.getOrPut(card) { LinkedHashMap() }
            synchronized(map) {
                val seen = map[name]
                if (seen != null) { seen.count++; seen.lastAt = now }
                else {
                    if (map.size >= LIMIT) map.entries.minByOrNull { it.value.lastAt }?.let { map.remove(it.key) }
                    map[name] = Seen(name, 1, now)
                }
            }
        }
        dirty = true
        if (now - savedAt > SAVE_EVERY_MS) flush(now)
    }

    fun onHello(h: TlsHandshake, cards: List<String>?) = record(cards, h.fingerprint.verifiedClearName)

    /** Чаще всего встречающиеся узлы карточки. */
    fun snapshot(card: String): List<Seen> {
        val map = perCard[card] ?: return emptyList()
        return synchronized(map) { map.values.map { Seen(it.host, it.count, it.lastAt) } }.sortedByDescending { it.count }
    }

    internal fun clearMemoryForTest() { perCard.clear(); file = null }
    internal fun reloadForTest(context: android.content.Context) = attach(context)

    fun clear(card: String) { perCard.remove(card); dirty = true; flush() }
    fun clearAll() { perCard.clear(); dirty = true; flush() }

    /** Записывает список на диск, если он менялся. Вызывается редко и при остановке службы. */
    @Synchronized fun flush(now: Long = System.currentTimeMillis()) {
        val target = file ?: return
        if (!dirty) return
        dirty = false; savedAt = now
        runCatching {
            val root = org.json.JSONObject()
            perCard.forEach { (card, map) ->
                val rows = org.json.JSONArray()
                synchronized(map) { map.values.forEach { rows.put(org.json.JSONArray().put(it.host).put(it.count).put(it.lastAt)) } }
                if (rows.length() > 0) root.put(card, rows)
            }
            val temp = java.io.File(target.parentFile, target.name + ".tmp")
            temp.writeText(root.toString())
            if (!temp.renameTo(target)) { target.delete(); temp.renameTo(target) }
        }
    }
}
