package ms.contour.scope.uce

import ms.contour.scope.network.SafeHttp
import ms.contour.scope.network.AddressGuard
import org.json.JSONArray
import org.json.JSONObject
import java.net.URI
import java.security.KeyFactory
import java.security.Signature
import java.security.spec.X509EncodedKeySpec
import java.util.UUID

enum class SourceState(val title: String) { ACTIVE("Active"), DEGRADED("Degraded"), UNAVAILABLE("Unavailable"), QUARANTINE("Quarantine"), DISABLED("Disabled") }

data class Source(
    val id: String,
    val name: String,
    val url: String,
    /** Протокол для строк без схемы (ip:port). null — источник содержит полные ссылки. */
    val defaultProtocol: Protocol? = null,
    val builtIn: Boolean = false,
    val enabled: Boolean = true,
    val periodMinutes: Int = 60,
    val addedAt: Long = System.currentTimeMillis(),
    val fetchedAt: Long = 0,
    val httpStatus: Int = 0,
    val received: Int = 0,
    val unique: Int = 0,
    val checked: Int = 0,
    val working: Int = 0,
    val averageLoadMs: Long = 0,
    val errors: Int = 0,
    val lastError: String = "",
    val etag: String = "",
    val lastModified: String = "",
    val importKey: String = ""
) {
    val state: SourceState get() = when {
        !enabled -> SourceState.DISABLED
        errors >= 6 -> SourceState.QUARANTINE
        errors >= 3 -> SourceState.UNAVAILABLE
        errors > 0 || (fetchedAt > 0 && received == 0) -> SourceState.DEGRADED
        else -> SourceState.ACTIVE
    }
    /** Доля работающих среди проверенных. */
    val yield: Int get() = if (checked == 0) 0 else working * 100 / checked

    /** Интервал повторного запроса растёт при последовательных ошибках: период×2ⁿ, не более суток. */
    fun nextFetchAt(): Long = if (fetchedAt == 0L) 0 else
        fetchedAt + minOf(24 * 60L, periodMinutes.toLong() * (1L shl errors.coerceAtMost(8))) * 60_000L

    /** Исправный источник загружается по каждому ручному запуску, сбойный — не раньше своей отсрочки. */
    fun dueForFetch(now: Long): Boolean = errors == 0 || now >= nextFetchAt()

    fun toJson(): JSONObject = JSONObject().put("id", id).put("name", name).put("url", url).put("protocol", defaultProtocol?.wire ?: "")
        .put("builtIn", builtIn).put("enabled", enabled).put("period", periodMinutes).put("addedAt", addedAt).put("fetchedAt", fetchedAt)
        .put("http", httpStatus).put("received", received).put("unique", unique).put("checked", checked).put("working", working)
        .put("avg", averageLoadMs).put("errors", errors).put("lastError", lastError)
        .put("etag", etag).put("lastModified", lastModified).put("importKey", importKey)

    companion object {
        fun fromJson(o: JSONObject) = Source(
            o.getString("id"), o.optString("name"), o.getString("url"), Protocol.of(o.optString("protocol")), o.optBoolean("builtIn"),
            o.optBoolean("enabled", true), o.optInt("period", 60).coerceIn(10, 1440), o.optLong("addedAt"), o.optLong("fetchedAt"),
            o.optInt("http"), o.optInt("received"), o.optInt("unique"), o.optInt("checked"), o.optInt("working"),
            o.optLong("avg"), o.optInt("errors"), o.optString("lastError"),
            o.optString("etag"), o.optString("lastModified"), o.optString("importKey"))
    }
}

/**
 * Формат реестра: {"format":1,"version":N,"sources":[{"id","name","url","protocol","period"}]}.
 * Реестр содержит только данные; исполняемого содержимого в нём нет.
 */
object RegistryFormat {
    const val FORMAT = 1
    data class Registry(val version: Int, val sources: List<Source>)

    fun parse(text: String): Registry {
        require(text.length <= 512 * 1024) { "Реестр слишком большой" }
        val root = JSONObject(text)
        require(root.getInt("format") == FORMAT) { "Неподдерживаемая версия формата реестра" }
        val array = root.getJSONArray("sources")
        require(array.length() in 1..500) { "Недопустимое число источников" }
        val sources = (0 until array.length()).map { i ->
            val o = array.getJSONObject(i)
            val url = o.getString("url")
            require(SourceFetcher.validUrl(url, requireHttps = true)) { "Недопустимый адрес источника" }
            val id = o.getString("id")
            require(Regex("[a-z0-9._-]{1,64}").matches(id)) { "Недопустимый идентификатор" }
            Source(id, o.getString("name").take(80), url, Protocol.of(o.optString("protocol")), builtIn = true, periodMinutes = o.optInt("period", 60).coerceIn(10, 1440))
        }
        require(sources.map { it.id }.toSet().size == sources.size) { "Повторяющиеся идентификаторы" }
        return Registry(root.getInt("version"), sources)
    }

    /** Подпись ECDSA P-256 / SHA-256 в Base64 над точными байтами файла. */
    fun verify(data: ByteArray, signatureBase64: String, publicKeyBase64: String): Boolean = runCatching {
        val decoder = java.util.Base64.getMimeDecoder()
        val key = KeyFactory.getInstance("EC").generatePublic(X509EncodedKeySpec(decoder.decode(publicKeyBase64)))
        Signature.getInstance("SHA256withECDSA").run { initVerify(key); update(data); verify(decoder.decode(signatureBase64.trim())) }
    }.getOrDefault(false)
}

class SourceRegistry(private val db: UceDatabase, private val bundled: () -> String) {
    private val shippedRegistry by lazy { RegistryFormat.parse(bundled()) }
    private fun rows(): List<Source> =
        db.sourceRows().mapNotNull { runCatching { Source.fromJson(JSONObject(it)) }.getOrNull() }

    // A newer APK ships a new built-in catalog. Apply once, without resetting disabled
    // sources, their statistics or user-added URLs. A newer signed catalog takes precedence.
    // The separate shipped-version marker also respects an explicit registry rollback.
    @Synchronized fun all(): List<Source> {
        val base = shippedRegistry
        val stored = rows()
        val lastBundled = db.setting("registry.bundledVersion")?.toIntOrNull() ?: 0
        if (stored.none { it.builtIn } || (base.version > lastBundled && base.version > version)) {
            apply(activeRegistry(base), base.version)
            return rows()
        }
        if (base.version > lastBundled) db.putSetting("registry.bundledVersion", base.version.toString())
        return stored
    }

    private fun activeRegistry(base: RegistryFormat.Registry = shippedRegistry): RegistryFormat.Registry {
        val saved = db.setting("registry.current")?.let { runCatching { RegistryFormat.parse(it) }.getOrNull() }
        return if (saved != null && saved.version > base.version) saved else base
    }

    fun save(source: Source) = db.putSource(source.id, source.toJson().toString(), !source.builtIn)

    /** Atomic read-modify-write so late scan receipts never undo a user's choice. */
    internal fun modify(id: String, change: (Source) -> Source) = db.transaction {
        rows().firstOrNull { it.id == id }?.let { save(change(it)) }
    }

    internal fun setEnabled(id: String, enabled: Boolean) =
        modify(id) { it.copy(enabled = enabled, errors = if (enabled) 0 else it.errors) }

    internal fun recordFetch(receipt: Source, checked: Int, working: Int) = modify(receipt.id) { current ->
        // Ignore receipts for removed or reconfigured sources.
        if (current.url != receipt.url || current.defaultProtocol != receipt.defaultProtocol) current
        else current.copy(fetchedAt = receipt.fetchedAt, httpStatus = receipt.httpStatus,
            received = receipt.received, unique = receipt.unique, checked = checked, working = working,
            averageLoadMs = receipt.averageLoadMs, errors = receipt.errors, lastError = receipt.lastError,
            etag = receipt.etag, lastModified = receipt.lastModified, importKey = receipt.importKey)
    }

    internal fun recordChecks(id: String, checked: Int, working: Int) =
        modify(id) { it.copy(checked = checked, working = working) }

    fun addUser(name: String, url: String, protocol: Protocol?, periodMinutes: Int = 60): Source {
        require(SourceFetcher.validUrl(url, requireHttps = false)) { "Нужен адрес http(s) без пароля в части user@" }
        val source = Source("user-" + UUID.randomUUID(), name.ifBlank { URI(url).host }.take(80), url.trim(), protocol, periodMinutes = periodMinutes.coerceIn(10, 1440))
        save(source); return source
    }

    fun delete(source: Source) {
        // Встроенный источник не удаляется из реестра, а отключается: иначе он вернётся при обновлении.
        if (source.builtIn) setEnabled(source.id, false) else db.deleteSource(source.id)
    }

    /** Заменяет системные источники, сохраняя статистику и выбор пользователя. Пользовательские не затрагиваются. */
    private fun apply(registry: RegistryFormat.Registry, shippedVersion: Int? = null) = db.transaction {
        val old = db.sourceRows().mapNotNull { runCatching { Source.fromJson(JSONObject(it)) }.getOrNull() }.associateBy { it.id }
        val ids = registry.sources.map { it.id }.toSet()
        old.values.filter { it.builtIn && it.id !in ids }.forEach { db.deleteSource(it.id) }
        for (source in registry.sources) {
            val previous = old[source.id]
            if (previous != null && !previous.builtIn) continue
            save(if (previous == null) source else if (previous.url != source.url) source.copy(enabled = previous.enabled)
                else previous.copy(name = source.name, defaultProtocol = source.defaultProtocol))
        }
        db.putSetting("registry.version", registry.version.toString())
        if (shippedVersion != null) db.putSetting("registry.bundledVersion", shippedVersion.toString())
    }

    fun restoreDefaults() {
        apply(activeRegistry())
        all().filter { it.builtIn }.forEach { source -> modify(source.id) { it.copy(enabled = true, errors = 0, lastError = "") } }
    }

    val version: Int get() = db.setting("registry.version")?.toIntOrNull() ?: 0

    /** Устанавливает подписанное обновление; прежняя версия остаётся для отката. */
    fun install(data: ByteArray, signature: String, publicKey: String): Int {
        require(RegistryFormat.verify(data, signature, publicKey)) { "Подпись реестра не подтверждена" }
        val text = data.toString(Charsets.UTF_8)
        val registry = RegistryFormat.parse(text)
        require(registry.version > version) { "Версия реестра не новее установленной" }
        db.transaction {
            db.putSetting("registry.previous", db.setting("registry.current") ?: bundled())
            db.putSetting("registry.current", text)
            apply(registry)
        }
        return registry.version
    }

    fun rollback(): Boolean {
        val previous = db.setting("registry.previous") ?: return false
        val registry = RegistryFormat.parse(previous)
        db.transaction { db.putSetting("registry.current", previous); apply(registry) }
        return true
    }
}

/** Загрузка с ограничением объёма, редиректов и времени; каждый адрес перенаправления проверяется заново. */
class SourceFetcher(private val maxBytes: Int = LinkParser.MAX_INPUT, private val maxRedirects: Int = 4,
    private val http: SafeHttp = SafeHttp()) {
    data class Result(val status: Int, val body: String, val bytes: ByteArray, val elapsedMs: Long, val error: String = "",
        val etag: String = "", val lastModified: String = "")

    fun fetch(url: String, userProvided: Boolean, userAgent: String = "ContourScope-UCE/1",
        etag: String = "", lastModified: String = ""): Result {
        val started = System.currentTimeMillis()
        fun done(status: Int, bytes: ByteArray, error: String = "") =
            Result(status, bytes.toString(Charsets.UTF_8), bytes, System.currentTimeMillis() - started, error)
        if (!validUrl(url, requireHttps = !userProvided)) return done(0, ByteArray(0), "Недопустимый адрес")
        val r = http.get(SafeHttp.Request(url.trim(), userProvided, privateRedirects = userProvided, requireHttps = !userProvided,
            maxBytes = maxBytes, maxRedirects = maxRedirects, headers = mapOf("User-Agent" to userAgent),
            ifNoneMatch = etag, ifModifiedSince = lastModified))
        return done(r.status, r.body, when (r.failure) {
            SafeHttp.Failure.NONE -> ""
            SafeHttp.Failure.BAD_URL -> "Недопустимый адрес"
            SafeHttp.Failure.BLOCKED -> r.detail
            SafeHttp.Failure.TOO_MANY_REDIRECTS -> "Слишком много перенаправлений"
            SafeHttp.Failure.INSECURE_REDIRECT -> "Перенаправление с HTTPS на HTTP отклонено"
            SafeHttp.Failure.NO_LOCATION -> "Редирект без адреса"
            SafeHttp.Failure.HTTP -> "HTTP ${r.status}"
            SafeHttp.Failure.TOO_LARGE -> "Ответ больше ${maxBytes / 1024 / 1024} МБ"
            SafeHttp.Failure.TIMEOUT -> "Превышено время загрузки"
            SafeHttp.Failure.TYPE, SafeHttp.Failure.IO -> r.detail
        }).copy(etag = r.etag, lastModified = r.lastModified)
    }

    companion object {
        fun validUrl(url: String, requireHttps: Boolean): Boolean = runCatching {
            val uri = URI(url.trim())
            val scheme = uri.scheme?.lowercase()
            (scheme == "https" || (!requireHttps && scheme == "http")) && !uri.host.isNullOrBlank() && uri.rawUserInfo == null && url.length <= 2048
        }.getOrDefault(false)
    }
}

object SourceListIo {
    fun export(sources: List<Source>): String = JSONObject().put("format", RegistryFormat.FORMAT).put("sources", JSONArray().also { a ->
        sources.forEach { a.put(JSONObject().put("name", it.name).put("url", it.url).put("protocol", it.defaultProtocol?.wire ?: "").put("period", it.periodMinutes)) }
    }).toString(2)

    fun import(registry: SourceRegistry, text: String): Int {
        require(text.length <= 512 * 1024)
        val known = registry.all().map { it.url }.toHashSet()
        var added = 0
        val items: List<Triple<String, String, Protocol?>> = if (text.trim().startsWith("{")) {
            val a = JSONObject(text).getJSONArray("sources")
            (0 until minOf(a.length(), 500)).map { a.getJSONObject(it).let { o -> Triple(o.optString("name"), o.getString("url"), Protocol.of(o.optString("protocol"))) } }
        } else text.lines().map { it.trim() }.filter { it.startsWith("http") }.take(500).map { Triple("", it, null) }
        for ((name, url, protocol) in items) if (url !in known && SourceFetcher.validUrl(url, false)) { registry.addUser(name, url, protocol); known += url; added++ }
        return added
    }
}
