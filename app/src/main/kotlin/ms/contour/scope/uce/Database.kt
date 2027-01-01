package ms.contour.scope.uce

import android.content.ContentValues
import android.content.Context
import android.database.Cursor
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper

enum class Category(val title: String, internal val where: String) {
    ALL("Все", "blocked=0"),
    WORKING("Рабочие", "blocked=0 AND status IN ('VERIFIED','SLOW','DEGRADED')"),
    NEW("Новые", "blocked=0 AND discovered_at > :day"),
    UNTESTED("Непроверенные", "blocked=0 AND status IN ('UNTESTED','QUEUED','INCONCLUSIVE','REACHABLE')"),
    ELITE("Elite", "blocked=0 AND anonymity='ELITE'"),
    ANONYMOUS("Anonymous", "blocked=0 AND anonymity='ANONYMOUS'"),
    HTTPS("HTTPS", "blocked=0 AND https=1"),
    HTTP("HTTP", "blocked=0 AND protocol IN ('HTTP','HTTPS')"),
    SOCKS4("SOCKS4", "blocked=0 AND protocol IN ('SOCKS4','SOCKS4A')"),
    SOCKS5("SOCKS5", "blocked=0 AND protocol='SOCKS5'"),
    VPN("VPN-профили", "blocked=0 AND protocol NOT IN ('HTTP','HTTPS','SOCKS4','SOCKS4A','SOCKS5')"),
    SLOW("Медленные", "blocked=0 AND status='SLOW'"),
    TEMP("Временно недоступные", "blocked=0 AND status='TEMP_UNAVAILABLE'"),
    DEAD("Мёртвые", "blocked=0 AND status='DEAD'"),
    FAVORITE("Избранные", "blocked=0 AND favorite=1"),
    RESERVE("Резерв", "blocked=0 AND reserve=1"),
    BLOCKED("Чёрный список", "blocked=1")
}

enum class SortOrder(val title: String, internal val sql: String) {
    SCORE("по рейтингу", "CASE WHEN status IN ('VERIFIED','SLOW','DEGRADED') THEN 0 WHEN status IN ('UNTESTED','QUEUED','INCONCLUSIVE','REACHABLE') THEN 1 WHEN status='TEMP_UNAVAILABLE' THEN 2 ELSE 3 END, score DESC, CASE WHEN latency<0 THEN 1 ELSE 0 END, latency"),
    LATENCY("по задержке", "CASE WHEN latency<0 THEN 1 ELSE 0 END, latency"),
    CHECKED("по проверке", "checked_at DESC"),
    NEWEST("новые", "discovered_at DESC")
}

/** Страна в списке выбора: сколько в ней подходящих серверов и лучшая задержка (-1 — нет замеров). */
data class CountryCount(val code: String, val count: Int, val latency: Long)

data class CheckEntry(val at: Long, val outcome: Outcome, val latencyMs: Long, val reason: String)
data class SessionEntry(val id: Long, val startedAt: Long, val endedAt: Long, val mode: String, val server: String, val result: String)

/** Единое хранилище UCE. Таблицы соответствуют ТЗ; списки читаются только постранично. */
class UceDatabase(context: Context, private val cipher: SecretCipher, name: String? = "uce.db") :
    SQLiteOpenHelper(context.applicationContext, name, null, VERSION) {

    override fun onConfigure(db: SQLiteDatabase) {
        db.setForeignKeyConstraintsEnabled(true)
        if (databaseName != null) db.enableWriteAheadLogging()
    }

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL("""CREATE TABLE connection_servers(id INTEGER PRIMARY KEY AUTOINCREMENT, fingerprint TEXT NOT NULL UNIQUE,
            protocol TEXT NOT NULL, engine TEXT NOT NULL, host TEXT NOT NULL, port INTEGER NOT NULL, name TEXT NOT NULL,
            link TEXT NOT NULL, sealed INTEGER NOT NULL DEFAULT 0, source_id TEXT NOT NULL, user_provided INTEGER NOT NULL DEFAULT 0,
            discovered_at INTEGER NOT NULL, checked_at INTEGER NOT NULL DEFAULT 0, success_at INTEGER NOT NULL DEFAULT 0,
            alive_since INTEGER NOT NULL DEFAULT 0, next_check_at INTEGER NOT NULL DEFAULT 0, status TEXT NOT NULL,
            latency INTEGER NOT NULL DEFAULT -1, blocked INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT NULL DEFAULT 0,
            reserve INTEGER NOT NULL DEFAULT 0, https INTEGER, anonymity TEXT NOT NULL DEFAULT 'UNKNOWN',
            country TEXT NOT NULL DEFAULT '', exit_ip TEXT NOT NULL DEFAULT '', score INTEGER NOT NULL DEFAULT 0,
            last_error TEXT NOT NULL DEFAULT '')""")
        for (index in listOf("status, score", "protocol", "next_check_at", "score", "discovered_at", "checked_at", "country"))
            db.execSQL("CREATE INDEX idx_servers_${index.replace(", ", "_")} ON connection_servers($index)")
        db.execSQL("""CREATE TABLE connection_statistics(server_id INTEGER PRIMARY KEY REFERENCES connection_servers(id) ON DELETE CASCADE,
            checks INTEGER NOT NULL, successes INTEGER NOT NULL, failure_streak INTEGER NOT NULL, first_failure_at INTEGER NOT NULL,
            median INTEGER NOT NULL, recent TEXT NOT NULL)""")
        db.execSQL("""CREATE TABLE connection_checks(id INTEGER PRIMARY KEY AUTOINCREMENT,
            server_id INTEGER NOT NULL REFERENCES connection_servers(id) ON DELETE CASCADE,
            at INTEGER NOT NULL, outcome TEXT NOT NULL, latency INTEGER NOT NULL, reason TEXT NOT NULL)""")
        db.execSQL("CREATE INDEX idx_checks_server ON connection_checks(server_id, at)")
        db.execSQL("""CREATE TABLE connection_sources(id TEXT PRIMARY KEY, json TEXT NOT NULL, sealed INTEGER NOT NULL DEFAULT 0)""")
        db.execSQL("""CREATE TABLE connection_source_links(server_id INTEGER NOT NULL REFERENCES connection_servers(id) ON DELETE CASCADE,
            source_id TEXT NOT NULL, PRIMARY KEY(server_id, source_id))""")
        db.execSQL("CREATE TABLE connection_candidates(fingerprint TEXT PRIMARY KEY, queued_at INTEGER NOT NULL)")
        db.execSQL("CREATE TABLE connection_favorites(fingerprint TEXT PRIMARY KEY, added_at INTEGER NOT NULL)")
        db.execSQL("CREATE TABLE connection_blocklist(fingerprint TEXT PRIMARY KEY, reason TEXT NOT NULL, added_at INTEGER NOT NULL)")
        db.execSQL("""CREATE TABLE connection_sessions(id INTEGER PRIMARY KEY AUTOINCREMENT, started_at INTEGER NOT NULL,
            ended_at INTEGER NOT NULL DEFAULT 0, mode TEXT NOT NULL, server TEXT NOT NULL, result TEXT NOT NULL)""")
        db.execSQL("CREATE TABLE connection_settings(key TEXT PRIMARY KEY, value TEXT NOT NULL)")
    }

    override fun onUpgrade(db: SQLiteDatabase, oldVersion: Int, newVersion: Int) = Unit

    private inline fun <T> tx(block: (SQLiteDatabase) -> T): T {
        val db = writableDatabase
        db.beginTransactionNonExclusive()
        try { val result = block(db); db.setTransactionSuccessful(); return result } finally { db.endTransaction() }
    }

    /** Пакетная вставка с дедупликацией. Возвращает количество действительно новых записей. */
    fun insert(servers: List<ServerRecord>): Int = tx { db ->
        var added = 0
        for (s in servers) {
            val secret = s.hasSecret
            val values = ContentValues().apply {
                put("fingerprint", s.fingerprint); put("protocol", s.protocol.name); put("engine", s.engine.name)
                put("host", s.host); put("port", s.port); put("name", if (secret) s.name.take(120) else s.name)
                put("link", if (secret) cipher.seal(s.link) else s.link); put("sealed", if (secret) 1 else 0)
                put("source_id", s.sourceId); put("user_provided", if (s.userProvided) 1 else 0)
                put("discovered_at", s.discoveredAt); put("status", s.status.name)
                put("blocked", if (exists(db, "connection_blocklist", s.fingerprint)) 1 else 0)
                put("favorite", if (s.favorite || exists(db, "connection_favorites", s.fingerprint)) 1 else 0)
            }
            var id = db.insertWithOnConflict("connection_servers", null, values, SQLiteDatabase.CONFLICT_IGNORE)
            if (id >= 0) added++ else {
                id = db.rawQuery("SELECT id FROM connection_servers WHERE fingerprint=?", arrayOf(s.fingerprint)).use { if (it.moveToFirst()) it.getLong(0) else -1 }
                if (s.userProvided) db.execSQL("UPDATE connection_servers SET user_provided=1 WHERE id=?", arrayOf(id))
            }
            if (id >= 0 && s.sourceId.isNotEmpty()) db.execSQL("INSERT OR IGNORE INTO connection_source_links VALUES(?,?)", arrayOf<Any>(id, s.sourceId))
        }
        added
    }

    private fun exists(db: SQLiteDatabase, table: String, fingerprint: String) =
        db.rawQuery("SELECT 1 FROM $table WHERE fingerprint=?", arrayOf(fingerprint)).use { it.moveToFirst() }

    /** Сохраняет результат проверки атомарно: состояние, статистика и история. */
    fun record(serverId: Long, result: CheckResult): ServerRecord? = tx { db ->
        val current = byId(serverId) ?: return@tx null
        val merged = if (result.anonymity == Anonymity.UNKNOWN) result else result.copy(anonymity = AnonymityClassifier.merge(current.anonymity, result.anonymity))
        val next = StatusPolicy.apply(current, merged)
        db.update("connection_servers", ContentValues().apply {
            put("checked_at", next.checkedAt); put("success_at", next.successAt); put("alive_since", next.aliveSince)
            put("next_check_at", next.nextCheckAt); put("status", next.status.name); put("latency", next.latencyMs)
            if (next.https == null) putNull("https") else put("https", if (next.https) 1 else 0)
            put("anonymity", next.anonymity.name); put("country", next.country); put("exit_ip", next.exitIp)
            put("score", next.score); put("last_error", next.lastError)
        }, "id=?", arrayOf(serverId.toString()))
        db.insertWithOnConflict("connection_statistics", null, ContentValues().apply {
            put("server_id", serverId); put("checks", next.checks); put("successes", next.successes)
            put("failure_streak", next.failureStreak); put("first_failure_at", next.firstFailureAt)
            put("median", next.medianMs); put("recent", next.recentLatencies.joinToString(","))
        }, SQLiteDatabase.CONFLICT_REPLACE)
        db.insert("connection_checks", null, ContentValues().apply {
            put("server_id", serverId); put("at", result.at); put("outcome", result.outcome.name)
            put("latency", result.latencyMs); put("reason", result.reason.take(300))
        })
        next
    }

    private val select = "SELECT s.*, IFNULL(t.checks,0) AS checks, IFNULL(t.successes,0) AS successes, IFNULL(t.failure_streak,0) AS failure_streak, " +
        "IFNULL(t.first_failure_at,0) AS first_failure_at, IFNULL(t.median,-1) AS median, IFNULL(t.recent,'') AS recent " +
        "FROM connection_servers s LEFT JOIN connection_statistics t ON t.server_id=s.id"

    private fun read(c: Cursor): ServerRecord {
        fun s(n: String) = c.getString(c.getColumnIndexOrThrow(n))
        fun l(n: String) = c.getLong(c.getColumnIndexOrThrow(n))
        val sealed = l("sealed") == 1L
        val httpsIndex = c.getColumnIndexOrThrow("https")
        return ServerRecord(
            id = l("id"), fingerprint = s("fingerprint"), protocol = Protocol.valueOf(s("protocol")), host = s("host"), port = l("port").toInt(),
            name = s("name"), link = if (sealed) runCatching { cipher.open(s("link")) }.getOrDefault("") else s("link"),
            sourceId = s("source_id"), userProvided = l("user_provided") == 1L, discoveredAt = l("discovered_at"), checkedAt = l("checked_at"),
            successAt = l("success_at"), aliveSince = l("alive_since"), nextCheckAt = l("next_check_at"), status = ServerStatus.valueOf(s("status")),
            latencyMs = l("latency"), medianMs = l("median"), checks = l("checks").toInt(), successes = l("successes").toInt(),
            failureStreak = l("failure_streak").toInt(), firstFailureAt = l("first_failure_at"),
            recentLatencies = s("recent").split(',').mapNotNull { it.toLongOrNull() }, country = s("country"), exitIp = s("exit_ip"),
            https = if (c.isNull(httpsIndex)) null else c.getInt(httpsIndex) == 1, anonymity = Anonymity.valueOf(s("anonymity")),
            score = l("score").toInt(), favorite = l("favorite") == 1L, reserve = l("reserve") == 1L, blocked = l("blocked") == 1L,
            lastError = s("last_error")
        )
    }

    private fun list(sql: String, args: Array<String>): List<ServerRecord> = readableDatabase.rawQuery(sql, args).use { c ->
        val out = ArrayList<ServerRecord>(c.count); while (c.moveToNext()) out += read(c); out
    }

    fun byId(id: Long): ServerRecord? = list("$select WHERE s.id=?", arrayOf(id.toString())).firstOrNull()
    internal fun cloudWarpProfiles(): List<ServerRecord> = list(
        "$select WHERE s.source_id IN (?,?) AND s.user_provided=1 AND s.protocol IN ('WIREGUARD','WARP_MASQUE') AND s.blocked=0 ORDER BY s.id DESC LIMIT 25",
        arrayOf(CloudWarp.SOURCE,CloudMasque.SOURCE)).filter(CloudWarp::isProfile)

    /** Only personally imported/owned VLESS profiles, never scanner results. */
    internal fun warpRegistrationServers(): List<ServerRecord> = list(
        "$select WHERE s.user_provided=1 AND s.protocol='VLESS' AND s.blocked=0 AND s.status!='BLOCKLISTED' " +
            "ORDER BY CASE WHEN s.status IN ('VERIFIED','SLOW','DEGRADED') THEN 0 ELSE 1 END,s.score DESC,s.id DESC LIMIT 100",
        emptyArray()).filter(CloudRegistrationRoute::eligible)

    /** Тот же отбор, что [AppRoutes.usable], но запросом: список остаётся постраничным. */
    private val appsOnly: String by lazy {
        fun names(engine: Engine) = Protocol.entries.filter { it.engine == engine && AppRoutes.supported(it) }
            .joinToString(",") { "'${it.name}'" }
        "(protocol IN (${names(Engine.XRAY)}) OR " +
            "(protocol IN (${names(Engine.NATIVE)}) AND (https=1 OR (user_provided=1 AND https IS NULL))) OR " +
            "(protocol IN (${names(Engine.SINGBOX)}) AND user_provided=1 AND COALESCE(https, 1)=1))"
    }

    private fun filter(category: Category, search: String, now: Long, forApps: Boolean = false): Pair<String, Array<String>> {
        var where = category.where.replace(":day", (now - 86_400_000L).toString())
        if (forApps) where += " AND $appsOnly"
        if (search.isBlank()) return where to emptyArray()
        val like = "%" + search.trim().replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%"
        where += " AND (host LIKE ? ESCAPE '\\' OR name LIKE ? ESCAPE '\\' OR country LIKE ? ESCAPE '\\')"
        return where to arrayOf(like, like, like)
    }

    /** Что из выбранного фильтра не предлагается приложениям: нет проверки HTTPS или неподходящий протокол. */
    internal fun hiddenFromApps(category: Category, search: String = "", now: Long = System.currentTimeMillis()): HiddenServers {
        val (where, args) = filter(category, search, now)
        val supported = Protocol.entries.filter { AppRoutes.supported(it) }.joinToString(",") { "'${it.name}'" }
        return readableDatabase.rawQuery("SELECT SUM(CASE WHEN protocol IN ($supported) AND NOT COALESCE($appsOnly, 0) THEN 1 ELSE 0 END), " +
            "SUM(CASE WHEN protocol NOT IN ($supported) THEN 1 ELSE 0 END) FROM connection_servers WHERE $where", args)
            .use { it.moveToFirst(); HiddenServers(it.getInt(0), it.getInt(1)) }
    }

    fun page(category: Category, search: String = "", sort: SortOrder = SortOrder.SCORE, limit: Int = 100, offset: Int = 0,
             now: Long = System.currentTimeMillis(), forApps: Boolean = false, country: String? = null): List<ServerRecord> {
        var (where, args) = filter(category, search, now, forApps)
        if (country != null) { where += " AND country = ?"; args += country }
        return list("$select WHERE $where ORDER BY ${sort.sql}, s.id LIMIT $limit OFFSET $offset", args)
    }

    fun countries(category: Category, search: String = "", sort: SortOrder = SortOrder.LATENCY, now: Long = System.currentTimeMillis(),
                  forApps: Boolean = false): List<CountryCount> {
        val (where, args) = filter(category, search, now, forApps)
        val order = when (sort) {
            SortOrder.LATENCY -> "best IS NULL, best"
            SortOrder.SCORE -> "top DESC, total DESC"
            SortOrder.CHECKED -> "fresh DESC"
            SortOrder.NEWEST -> "newest DESC"
        }
        // Задержка берётся только у работающих: у отказавших она устарела.
        return readableDatabase.rawQuery("SELECT country, COUNT(*) AS total, MIN(CASE WHEN latency>=0 AND status IN ('VERIFIED','SLOW','DEGRADED') THEN latency END) AS best, " +
            "MAX(score) AS top, MAX(checked_at) AS fresh, MAX(discovered_at) AS newest FROM connection_servers WHERE $where " +
            "GROUP BY country ORDER BY $order, country='', country", args).use { c ->
            val out = ArrayList<CountryCount>(c.count)
            while (c.moveToNext()) out += CountryCount(c.getString(0), c.getInt(1), if (c.isNull(2)) -1L else c.getLong(2))
            out
        }
    }

    fun idOf(fingerprint: String): Long? = readableDatabase.rawQuery("SELECT id FROM connection_servers WHERE fingerprint=?", arrayOf(fingerprint))
        .use { if (it.moveToFirst()) it.getLong(0) else null }

    fun count(category: Category, search: String = "", now: Long = System.currentTimeMillis(), forApps: Boolean = false): Int {
        val (where, args) = filter(category, search, now, forApps)
        return readableDatabase.rawQuery("SELECT COUNT(*) FROM connection_servers WHERE $where", args).use { it.moveToFirst(); it.getInt(0) }
    }

    /** Идентификаторы для проверки; полные записи загружаются по одной, чтобы не держать базу в памяти. */
    fun ids(category: Category, protocols: Set<Protocol>, limit: Int, staleBefore: Long = Long.MAX_VALUE): LongArray {
        var where = category.where.replace(":day", (System.currentTimeMillis() - 86_400_000L).toString()) + " AND checked_at < $staleBefore"
        if (protocols.isNotEmpty()) where += " AND protocol IN (" + protocols.joinToString(",") { "'${it.name}'" } + ")"
        return readableDatabase.rawQuery("SELECT id FROM connection_servers WHERE $where ORDER BY checked_at, id LIMIT $limit", null).use { c ->
            LongArray(c.count) { c.moveToNext(); c.getLong(0) }
        }
    }

    /** Очередь фоновой перепроверки: резерв, избранное, новые, затем остальная база. */
    fun due(now: Long, limit: Int): List<ServerRecord> = list(
        "$select WHERE blocked=0 AND next_check_at<=? AND (checked_at>0 OR reserve=1 OR favorite=1 OR discovered_at>?) " +
            "ORDER BY reserve DESC, favorite DESC, CASE WHEN checked_at=0 THEN 0 ELSE 1 END, next_check_at LIMIT $limit",
        arrayOf(now.toString(), (now - 86_400_000L).toString()))

    fun candidates(limit: Int = 500, forApps: Boolean = false): List<ServerRecord> =
        list("$select WHERE blocked=0 AND status IN ('VERIFIED','SLOW','DEGRADED')${if (forApps) " AND $appsOnly" else ""} ORDER BY score DESC, latency LIMIT $limit", emptyArray())

    private fun flag(id: Long, column: String, value: Boolean) {
        writableDatabase.execSQL("UPDATE connection_servers SET $column=? WHERE id=?", arrayOf<Any>(if (value) 1 else 0, id))
    }

    fun setFavorite(server: ServerRecord, value: Boolean) = tx { db ->
        flag(server.id, "favorite", value)
        if (value) db.execSQL("INSERT OR IGNORE INTO connection_favorites VALUES(?,?)", arrayOf<Any>(server.fingerprint, System.currentTimeMillis()))
        else db.delete("connection_favorites", "fingerprint=?", arrayOf(server.fingerprint))
    }

    fun setReserve(id: Long, value: Boolean) = flag(id, "reserve", value)

    fun replaceReserve(ids: List<Long>) = tx { db ->
        db.execSQL("UPDATE connection_servers SET reserve=0 WHERE reserve=1")
        ids.forEach { flag(it, "reserve", true) }
    }

    fun block(server: ServerRecord, reason: String) = tx { db ->
        db.execSQL("INSERT OR REPLACE INTO connection_blocklist VALUES(?,?,?)", arrayOf<Any>(server.fingerprint, reason, System.currentTimeMillis()))
        db.execSQL("UPDATE connection_servers SET blocked=1, reserve=0, status='BLOCKLISTED' WHERE id=?", arrayOf(server.id))
    }

    fun blockFingerprint(fingerprint: String, reason: String) = tx { db ->
        db.execSQL("INSERT OR IGNORE INTO connection_blocklist VALUES(?,?,?)", arrayOf<Any>(fingerprint, reason, System.currentTimeMillis()))
        db.execSQL("UPDATE connection_servers SET blocked=1, reserve=0, status='BLOCKLISTED' WHERE fingerprint=?", arrayOf(fingerprint))
    }

    fun unblock(server: ServerRecord) = tx { db ->
        db.delete("connection_blocklist", "fingerprint=?", arrayOf(server.fingerprint))
        db.execSQL("UPDATE connection_servers SET blocked=0, status='UNTESTED' WHERE id=?", arrayOf(server.id))
    }

    fun delete(ids: Collection<Long>) = tx { db -> ids.forEach { db.delete("connection_servers", "id=?", arrayOf(it.toString())) } }

    /**
     * Очистка базы вместе с историей проверок. [keepOwn] оставляет заданные пользователем и избранные.
     * Чёрный список сохраняется в любом случае, чтобы исключённые не вернулись при следующей загрузке.
     */
    fun clearServers(keepOwn: Boolean): Int = tx { db ->
        db.delete("connection_candidates", null, null)
        if (keepOwn) db.delete("connection_servers", "user_provided=0 AND favorite=0", null)
        else { db.delete("connection_favorites", null, null); db.delete("connection_servers", "1", null) }
    }

    fun sourcesOf(serverId: Long): List<String> = readableDatabase.rawQuery(
        "SELECT source_id FROM connection_source_links WHERE server_id=?", arrayOf(serverId.toString())).use { c ->
        val out = ArrayList<String>(); while (c.moveToNext()) out += c.getString(0); out
    }

    /** Число проверок и успешных проверок за срок хранения истории. */
    fun checkTotals(): Pair<Int, Int> = readableDatabase.rawQuery(
        "SELECT COUNT(*), COUNT(CASE WHEN outcome='SUCCESS' THEN 1 END) FROM connection_checks", null).use { it.moveToFirst(); it.getInt(0) to it.getInt(1) }

    fun history(serverId: Long, limit: Int = 100): List<CheckEntry> = readableDatabase.rawQuery(
        "SELECT at,outcome,latency,reason FROM connection_checks WHERE server_id=? ORDER BY at DESC LIMIT $limit", arrayOf(serverId.toString())).use { c ->
        val out = ArrayList<CheckEntry>(); while (c.moveToNext()) out += CheckEntry(c.getLong(0), Outcome.valueOf(c.getString(1)), c.getLong(2), c.getString(3)); out
    }

    fun prune(now: Long = System.currentTimeMillis(), keepDays: Int = 14) = tx { db ->
        db.delete("connection_checks", "at<?", arrayOf((now - keepDays * 86_400_000L).toString()))
        db.execSQL("DELETE FROM connection_sessions WHERE id NOT IN (SELECT id FROM connection_sessions ORDER BY id DESC LIMIT 500)")
        // Давно мёртвые адреса из публичных списков, ни разу не работавшие.
        db.execSQL("DELETE FROM connection_servers WHERE status='DEAD' AND success_at=0 AND favorite=0 AND user_provided=0 AND blocked=0 AND discovered_at<${now - keepDays * 86_400_000L}")
    }

    fun startSession(mode: String, server: String): Long = writableDatabase.insert("connection_sessions", null, ContentValues().apply {
        put("started_at", System.currentTimeMillis()); put("mode", mode); put("server", server); put("result", "подключение")
    })

    fun updateSession(id: Long, result: String, ended: Boolean) {
        writableDatabase.update("connection_sessions", ContentValues().apply {
            put("result", result.take(300)); if (ended) put("ended_at", System.currentTimeMillis())
        }, "id=?", arrayOf(id.toString()))
    }

    fun sessions(limit: Int = 50): List<SessionEntry> = readableDatabase.rawQuery(
        "SELECT id,started_at,ended_at,mode,server,result FROM connection_sessions ORDER BY id DESC LIMIT $limit", null).use { c ->
        val out = ArrayList<SessionEntry>(); while (c.moveToNext()) out += SessionEntry(c.getLong(0), c.getLong(1), c.getLong(2), c.getString(3), c.getString(4), c.getString(5)); out
    }

    fun setting(key: String): String? = readableDatabase.rawQuery("SELECT value FROM connection_settings WHERE key=?", arrayOf(key)).use { if (it.moveToFirst()) it.getString(0) else null }

    fun putSetting(key: String, value: String) {
        writableDatabase.execSQL("INSERT OR REPLACE INTO connection_settings VALUES(?,?)", arrayOf<Any>(key, value))
    }

    /** Источники: адрес пользовательской подписки может содержать токен, поэтому такие записи шифруются. */
    fun sourceRows(): List<String> = readableDatabase.rawQuery("SELECT json, sealed FROM connection_sources ORDER BY rowid", null).use { c ->
        val out = ArrayList<String>()
        while (c.moveToNext()) runCatching { if (c.getInt(1) == 1) cipher.open(c.getString(0)) else c.getString(0) }.getOrNull()?.let(out::add)
        out
    }

    fun putSource(id: String, json: String, secret: Boolean) = tx { db ->
        val values = ContentValues().apply {
            put("json", if (secret) cipher.seal(json) else json)
            put("sealed", if (secret) 1 else 0)
        }
        // UPDATE preserves rowid: scan progress must not move the row under a user's finger.
        if (db.update("connection_sources", values, "id=?", arrayOf(id)) == 0) {
            values.put("id", id)
            db.insertOrThrow("connection_sources", null, values)
        }
        Unit
    }

    fun deleteSource(id: String) { writableDatabase.delete("connection_sources", "id=?", arrayOf(id)) }

    fun sourceResults(sourceId: String): Pair<Int, Int> = readableDatabase.rawQuery(
        "SELECT COUNT(CASE WHEN s.checked_at>0 THEN 1 END), COUNT(CASE WHEN s.status IN ('VERIFIED','SLOW','DEGRADED') THEN 1 END) " +
            "FROM connection_source_links l JOIN connection_servers s ON s.id=l.server_id WHERE l.source_id=?", arrayOf(sourceId)).use {
        it.moveToFirst(); it.getInt(0) to it.getInt(1)
    }

    // Exclusive contribution: a verified endpoint found by exactly one source.
    fun exclusiveWorkingBySource(): Map<String, Int> = readableDatabase.rawQuery(
        "SELECT l.source_id, COUNT(*) FROM connection_source_links l JOIN connection_servers s ON s.id=l.server_id " +
            "WHERE s.blocked=0 AND s.status IN ('VERIFIED','SLOW','DEGRADED') " +
            "AND NOT EXISTS (SELECT 1 FROM connection_source_links other WHERE other.server_id=l.server_id AND other.source_id<>l.source_id) " +
            "GROUP BY l.source_id", null).use { c -> buildMap { while (c.moveToNext()) put(c.getString(0), c.getInt(1)) } }

    fun dueWorking(protocols: Set<Protocol>, now: Long, limit: Int = 150): LongArray {
        var where = "blocked=0 AND status IN ('VERIFIED','SLOW','DEGRADED') AND next_check_at <= $now"
        if (protocols.isNotEmpty()) where += " AND protocol IN (" + protocols.joinToString(",") { "'${it.name}'" } + ")"
        return readableDatabase.rawQuery("SELECT id FROM connection_servers WHERE $where ORDER BY reserve DESC, favorite DESC, score DESC, checked_at LIMIT ${limit.coerceIn(0, 1000)}", null).use { c ->
            LongArray(c.count) { c.moveToNext(); c.getLong(0) }
        }
    }

    fun transaction(block: () -> Unit) = tx { block() }

    /** Серверы, до проверки которых очередь не дошла: например, после остановки сканера. */
    fun untested(protocols: Set<Protocol>, limit: Int = 100_000): LongArray {
        var where = "blocked=0 AND status IN ('UNTESTED','QUEUED') AND checked_at=0"
        if (protocols.isNotEmpty()) where += " AND protocol IN (" + protocols.joinToString(",") { "'${it.name}'" } + ")"
        return readableDatabase.rawQuery("SELECT id FROM connection_servers WHERE $where ORDER BY id LIMIT $limit", null).use { c ->
            LongArray(c.count) { c.moveToNext(); c.getLong(0) }
        }
    }

    fun maxId(): Long = readableDatabase.rawQuery("SELECT IFNULL(MAX(id),0) FROM connection_servers", null).use { it.moveToFirst(); it.getLong(0) }

    fun idsAfter(id: Long): List<Long> = readableDatabase.rawQuery(
        "SELECT id FROM connection_servers WHERE id>? AND blocked=0 ORDER BY id", arrayOf(id.toString())).use { c ->
        val out = ArrayList<Long>(c.count); while (c.moveToNext()) out += c.getLong(0); out
    }

    companion object { const val VERSION = 1 }
}
