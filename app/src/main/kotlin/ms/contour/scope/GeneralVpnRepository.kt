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
    interface Secrets { fun get(key: String): String; fun put(key: String, value: String); fun has(key: String): Boolean }
    data class Source(val id: String, val name: String, val host: String, val members: Set<String>, val updatedAt: Long)
    data class Result(val found: Int, val added: Int, val skipped: Int = 0)
    data class Batch(val profiles: List<String>, val skipped: Int)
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
            override fun has(key: String) = store.has(key)
        },
        { url -> SafeHttp().get(downloadRequest(url)) }
    )

    companion object {
        private val lock = Any()
        private const val KEY = "general.vpn.subscriptions.v1"
        const val MAX_BYTES = 2 * 1024 * 1024
        const val MAX_PROFILES = 500
        const val MAX_SOURCES = 20
        const val MAX_MEMBERS = 5000
        fun forTest(profiles: Profiles, secrets: Secrets, fetch: (String) -> SafeHttp.Response) =
            GeneralVpnRepository(profiles,secrets,fetch)
        fun failure(error: Throwable): String {
            val message=error.message.orEmpty()
            val safe=listOf("Нужна HTTPS","Список больше","Слишком много строк","Не больше","Рабочих поддерживаемых",
                "Подписка недоступна","Превышено время","Ответ подписки","Небезопасное перенаправление",
                "Адрес перенаправления","Не удалось проверить TLS","Защищённый список недоступен",
                "Не удалось прочитать защищённый список","Подписка не найдена")
            return message.takeIf { value -> value.length<=180 && !value.contains("://") && value.none(Char::isISOControl) &&
                safe.any { value.startsWith(it) } } ?: "Операция не выполнена; прежние профили сохранены"
        }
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

        /** Only valid supported profiles are imported from mixed feeds. Unsupported lines are counted, never misreported as servers. */
        fun parse(raw: String): List<String> = parseBatch(raw).profiles
        fun parseBatch(raw: String): Batch {
            require(raw.toByteArray(Charsets.UTF_8).size <= MAX_BYTES) { "Список больше 2 МБ" }
            var body = raw.trim().removePrefix("\uFEFF")
            if (!body.startsWith("{") && "://" !in body) {
                val compact = body.filterNot(Char::isWhitespace)
                if(compact.isNotEmpty() && compact.matches(Regex("[A-Za-z0-9+/_=-]+")))
                    body = runCatching { String(Base64.decode(compact,Base64.DEFAULT),Charsets.UTF_8) }
                        .recoverCatching { String(Base64.decode(compact,Base64.DEFAULT or Base64.URL_SAFE),Charsets.UTF_8) }
                        .getOrDefault(body).trim()
            }
            val links = if(body.startsWith("{"))listOf(body) else body.lines().map(String::trim).filter(String::isNotEmpty)
            require(links.size <= 5000) { "Слишком много строк подписки" }
            val seen=HashSet<String>();val result=ArrayList<String>();var skipped=0
            for(line in links) {
                if(line.startsWith("#"))continue
                val parsed=runCatching { XrayProfileParser.parse(line) }.getOrNull()
                if(parsed==null){skipped++;continue}
                val label=parsed.name.orEmpty().lowercase().replace('ё','е').trim()
                if(listOf("ошибка импорта","ошибка подписки","подписка истекла","subscription expired","key import error").any {label.contains(it)}) {
                    skipped++;continue
                }
                val identity=parsed.type+"|"+parsed.endpoint+"|"+(parsed.outbound?.toString()?:parsed.fullConfig?.toString())
                if(seen.add(identity))result+=line
                require(result.size<=MAX_PROFILES) { "Не больше 500 действительных профилей" }
            }
            require(result.isNotEmpty()) { "Рабочих поддерживаемых профилей не найдено" }
            return Batch(result,skipped)
        }
    }

    private fun read(): List<Saved> {
        val raw = secrets.get(KEY)
        if (raw.isBlank()) {
            check(!secrets.has(KEY)) { "Защищённый список недоступен. Прежние данные не перезаписаны." }
            return emptyList()
        }
        return try {
            val a = JSONArray(raw)
            require(a.length() <= MAX_SOURCES)
            (0 until a.length()).map { i ->
                val o = a.getJSONObject(i)
                val members = o.getJSONArray("members")
                require(members.length()<=MAX_MEMBERS)
                Saved(o.getString("id"),o.getString("name"),subscriptionUrl(o.getString("url")),
                    (0 until members.length()).map { members.getString(it) }.toSet(),o.optLong("updatedAt"))
            }
        } catch (_: Exception) { throw IllegalStateException("Не удалось прочитать защищённый список подписок") }
    }
    private fun save(items: List<Saved>) {
        require(items.all { it.members.size<=MAX_MEMBERS }) { "Не больше 5000 сохранённых привязок на подписку; прежний список сохранён" }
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
    fun importProfiles(text: String, name: String): Result = synchronized(lock) {
        val trimmed = text.trim()
        if (trimmed.startsWith("https://",true) || trimmed.startsWith("http://",true)) {
            val url = subscriptionUrl(trimmed)
            val items = read()
            val previous = items.firstOrNull { it.url == url }
            require(previous != null || items.size < MAX_SOURCES) { "Не больше 20 подписок" }
            val response = fetch(url)
            require(response.ok && response.status in 200..299) { responseError(response) }
            val batch = parseBatch(String(response.body,Charsets.UTF_8))
            val result = insert(batch)
            val saved = Saved(previous?.id ?: UUID.randomUUID().toString(),
                name.trim().filterNot(Char::isISOControl).take(60).ifBlank { previous?.name ?: "Подписка" },url,
                if(batch.skipped>0)previous?.members.orEmpty()+result.first else result.first,System.currentTimeMillis())
            save(items.filterNot { it.id == saved.id } + saved)
            result.second
        } else insert(parseBatch(trimmed)).second
    }

    fun refresh(id: String): Result = synchronized(lock) {
        val items = read()
        val source = items.singleOrNull { it.id == id } ?: throw IllegalArgumentException("Подписка не найдена")
        val response = fetch(source.url)
        require(response.ok && response.status in 200..299) { responseError(response) }
        val batch=parseBatch(String(response.body,Charsets.UTF_8))
        val result = insert(batch)
        save(items.map { if (it.id == id) it.copy(members=if(batch.skipped>0)it.members+result.first else result.first,updatedAt=System.currentTimeMillis()) else it })
        result.second
    }

    private fun responseError(r: SafeHttp.Response): String = when {
        r.status>=400 -> "Подписка недоступна: HTTP "+r.status
        r.failure==SafeHttp.Failure.TIMEOUT -> "Превышено время загрузки подписки"
        r.failure==SafeHttp.Failure.TOO_LARGE -> "Ответ подписки больше 2 МБ"
        r.failure==SafeHttp.Failure.INSECURE_REDIRECT -> "Небезопасное перенаправление HTTPS → HTTP отклонено"
        r.failure==SafeHttp.Failure.BLOCKED -> "Адрес перенаправления не разрешён"
        else -> "Не удалось проверить TLS или подключиться к серверу подписки"
    }
    fun remove(id: String) = synchronized(lock) { save(read().filterNot { it.id == id }) }

    private fun insert(batch: Batch): Pair<Set<String>,Result> {
        val ids = LinkedHashSet<String>(); var added = 0
        for (link in batch.profiles) {
            val (id,created) = profiles.insert(link)
            ids += id; if (created) added++
        }
        return ids to Result(batch.profiles.size,added,batch.skipped)
    }
}
