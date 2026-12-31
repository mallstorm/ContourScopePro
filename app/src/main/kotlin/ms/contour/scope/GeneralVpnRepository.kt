package ms.contour.scope

import android.content.Context
import android.util.Base64
import ms.contour.scope.network.SafeHttp
import ms.contour.scope.storage.SecureStore
import org.json.JSONArray
import org.json.JSONObject
import java.net.URI
import java.util.UUID

/** General VPN catalogue only. No app-card store or tunnel actions are reachable here. */
class GeneralVpnRepository private constructor(
    private val profiles: Profiles,
    private val secrets: Secrets,
    private val fetch: (String) -> SafeHttp.Response
) {
    interface Profiles {
        fun all(): List<XrayProfileStore.Info>
        fun insert(raw: String): Pair<String, Boolean>
    }
    interface Secrets { fun get(key: String): String; fun put(key: String, value: String) }
    data class Source(val id: String, val name: String, val host: String, val members: Set<String>, val updatedAt: Long)
    data class Result(val found: Int, val added: Int)
    private data class Saved(val id: String, val name: String, val url: String, val members: Set<String>, val updatedAt: Long)
    constructor(context: Context) : this(
        object : Profiles {
            private val store = XrayProfileStore(context.applicationContext)
            override fun all() = store.profiles()
            override fun insert(raw: String): Pair<String, Boolean> {
                val created = booleanArrayOf(false)
                val info = store.importFromCatalogue(raw, created)
                return info.id to created[0]
            }
        },
        object : Secrets {
            private val store = SecureStore(context.applicationContext)
            override fun get(key: String) = store.get(key)
            override fun put(key: String, value: String) = store.put(key,value)
        },
        { url -> SafeHttp().get(downloadRequest(url)) }
    )

    companion object {
        private val lock = Any()
        private const val KEY = "general.vpn.subscriptions.v1"
        const val MAX_BYTES = 2 * 1024 * 1024
        const val MAX_PROFILES = 500
        const val MAX_SOURCES = 20
        fun forTest(profiles: Profiles, secrets: Secrets, fetch: (String) -> SafeHttp.Response) =
            GeneralVpnRepository(profiles,secrets,fetch)
        fun downloadRequest(url: String) = SafeHttp.Request(subscriptionUrl(url),userProvided=true,privateRedirects=false,
            requireHttps=true,maxBytes=MAX_BYTES,maxRedirects=3,deadlineMs=30_000,
            headers=mapOf("User-Agent" to "ContourScope-GeneralVPN/1","Accept" to "text/plain, application/json, */*"))

        fun subscriptionUrl(raw: String): String {
            val value = raw.trim()
            require(value.length in 1..2048 && value.none { it.isWhitespace() || it.isISOControl() }) { "Нужна HTTPS-ссылка подписки" }
            val u = runCatching { URI(value) }.getOrNull()
            require(u != null && u.scheme.equals("https",true) && !u.host.isNullOrBlank() &&
                u.rawUserInfo == null && u.rawFragment == null && (u.port == -1 || u.port in 1..65535)) { "Нужна HTTPS-ссылка без пароля и фрагмента" }
            return value
        }

        /** Validate whole batch first; placeholder panel errors must not become usable-looking profiles. */
        fun parse(raw: String): List<String> {
            require(raw.toByteArray(Charsets.UTF_8).size <= MAX_BYTES) { "Список больше 2 МБ" }
            var body = raw.trim().removePrefix("\uFEFF")
            if (!body.startsWith("{") && "://" !in body) {
                val compact = body.filterNot(Char::isWhitespace)
                require(compact.length <= MAX_BYTES && compact.matches(Regex("[A-Za-z0-9+/_=-]+"))) { "Список профилей не распознан" }
                body = runCatching { String(Base64.decode(compact,Base64.DEFAULT),Charsets.UTF_8) }
                    .recoverCatching { String(Base64.decode(compact,Base64.DEFAULT or Base64.URL_SAFE),Charsets.UTF_8) }
                    .getOrElse { throw IllegalArgumentException("Base64-подписка не распознана") }.trim()
            }
            val links = if (body.startsWith("{")) listOf(body) else body.lines().map(String::trim)
                .filter { it.isNotEmpty() && !it.startsWith("#") }
            require(links.isNotEmpty() && links.size <= MAX_PROFILES) { "Нужно от 1 до 500 профилей" }
            val seen = HashSet<String>()
            val result = ArrayList<String>()
            for (line in links) {
                val parsed = runCatching { XrayProfileParser.parse(line) }.getOrNull()
                    ?: throw IllegalArgumentException("Список содержит неподдерживаемый или повреждённый профиль")
                val label = parsed.name.orEmpty().lowercase().replace('ё','е').trim()
                require(listOf("ошибка импорта","ошибка подписки","подписка истекла","subscription expired","key import error")
                    .none { label.contains(it) }) { "Подписка вернула сообщение об ошибке вместо профилей" }
                val identity = parsed.type + "|" + parsed.endpoint + "|" + (parsed.outbound?.toString() ?: parsed.fullConfig?.toString())
                if (seen.add(identity)) result += line
            }
            return result
        }
    }

    private fun read(): List<Saved> {
        val raw = secrets.get(KEY)
        if (raw.isBlank()) return emptyList()
        return try {
            val a = JSONArray(raw)
            require(a.length() <= MAX_SOURCES)
            (0 until a.length()).map { i ->
                val o = a.getJSONObject(i)
                val members = o.getJSONArray("members")
                Saved(o.getString("id"),o.getString("name"),subscriptionUrl(o.getString("url")),
                    (0 until members.length()).map { members.getString(it) }.toSet(),o.optLong("updatedAt"))
            }
        } catch (_: Exception) { throw IllegalStateException("Не удалось прочитать защищённый список подписок") }
    }
    private fun save(items: List<Saved>) {
        val a = JSONArray()
        items.forEach { s -> a.put(JSONObject().put("id",s.id).put("name",s.name).put("url",s.url)
            .put("members",JSONArray(s.members.sorted())).put("updatedAt",s.updatedAt)) }
        secrets.put(KEY,a.toString())
    }

    fun sources(): List<Source> = synchronized(lock) {
        val ids = profiles.all().map { it.id }.toSet()
        read().map { Source(it.id,it.name,URI(it.url).host,it.members.intersect(ids),it.updatedAt) }
    }

    /** URL and all credentials remain solely in encrypted storage. An update never selects/deletes a profile. */
    fun import(text: String, name: String): Result = synchronized(lock) {
        val trimmed = text.trim()
        if (trimmed.startsWith("https://",true) || trimmed.startsWith("http://",true)) {
            val url = subscriptionUrl(trimmed)
            val items = read()
            val previous = items.firstOrNull { it.url == url }
            require(previous != null || items.size < MAX_SOURCES) { "Не больше 20 подписок" }
            val response = fetch(url)
            require(response.ok && response.status in 200..299) { "Не удалось загрузить подписку: HTTP ${response.status}" }
            val links = parse(String(response.body,Charsets.UTF_8))
            val result = insert(links)
            val saved = Saved(previous?.id ?: UUID.randomUUID().toString(),
                name.trim().filterNot(Char::isISOControl).take(60).ifBlank { previous?.name ?: "Подписка" },url,result.first,System.currentTimeMillis())
            save(items.filterNot { it.id == saved.id } + saved)
            result.second
        } else insert(parse(trimmed)).second
    }

    fun refresh(id: String): Result = synchronized(lock) {
        val items = read()
        val source = items.singleOrNull { it.id == id } ?: throw IllegalArgumentException("Подписка не найдена")
        val response = fetch(source.url)
        require(response.ok && response.status in 200..299) { "Не удалось обновить подписку: HTTP ${response.status}" }
        val result = insert(parse(String(response.body,Charsets.UTF_8)))
        save(items.map { if (it.id == id) it.copy(members=result.first,updatedAt=System.currentTimeMillis()) else it })
        result.second
    }

    fun remove(id: String) = synchronized(lock) { save(read().filterNot { it.id == id }) }

    private fun insert(links: List<String>): Pair<Set<String>,Result> {
        val ids = LinkedHashSet<String>(); var added = 0
        for (link in links) {
            val (id,created) = profiles.insert(link)
            ids += id; if (created) added++
        }
        return ids to Result(links.size,added)
    }
}
