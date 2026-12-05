package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.XrayProfileStore
import ms.contour.scope.keys.KeyBlocklistStore
import ms.contour.scope.keys.KeyCandidateStore
import ms.contour.scope.keys.KeyItem
import ms.contour.scope.keys.KeySettings
import ms.contour.scope.keys.KeyStore

data class LegacyData(
    val keys: List<KeyItem>, val profiles: List<String>, val blocked: List<Pair<String, String>>, val userSources: List<String>
)

data class MigrationReport(val servers: Int, val blocked: Int, val sources: Int, val skipped: Int)

/** Перенос выполняется одной транзакцией, повторяемо; исходные файлы и настройки не изменяются. */
object Migration {
    private const val MARK = "migration.v1"
    private const val SETTINGS_MARK = "migration.settings.v1"

    /** Настройки комбайна, не содержащие адресов и запросов: только их можно хранить открыто. */
    private val PLAIN_SETTINGS = setOf("pages", "depth", "sites", "threads", "psites", "tcpThreads", "xthreads", "sthreads", "pthreads",
        "collect", "klimit", "timeout", "tls", "search", "plimit", "deepLimit", "ipv6", "kinds")

    fun readLegacySettings(context: Context): Map<String, Any?> = context.getSharedPreferences("keyhub", Context.MODE_PRIVATE).all

    /**
     * Переносит настройки комбайна один раз; исходный файл не изменяется. Значения копируются в базу, а у тех,
     * что имеют соответствие в центре, применяются, если пользователь ещё не задал своё. Возвращает число скопированных.
     */
    fun migrateSettings(db: UceDatabase, legacy: Map<String, Any?>): Int {
        if (db.setting(SETTINGS_MARK) != null) return 0
        var copied = 0
        db.transaction {
            for ((key, value) in legacy) if (key in PLAIN_SETTINGS && value != null) { db.putSetting("legacy.keyhub.$key", value.toString()); copied++ }
            fun adopt(old: String, new: String, range: IntRange) {
                val value = legacy[old] as? Int ?: return
                if (db.setting(new) == null) db.putSetting(new, value.coerceIn(range).toString())
            }
            // Прежний порог в одну секунду отбраковывал рабочие серверы, поэтому нижняя граница выше.
            adopt("timeout", "scan.timeout", 4000..20000)
            adopt("pthreads", "scan.custom.proxy", 1..96)
            adopt("xthreads", "scan.custom.xray", 1..12)
            db.putSetting(SETTINGS_MARK, System.currentTimeMillis().toString())
        }
        return copied
    }

    internal fun parseOwnProfile(raw: String): ServerRecord? {
        val link = raw.trim()
        val normalized = if (link.startsWith("httpproxy://", true)) "http://" + link.substringAfter("://") else link
        return LinkParser.parse(normalized, "vpn-profiles", true)
    }

    /** Existing installations may have added servers after migration.v1 ran. Do not remove the original profiles. */
    fun syncRetiredProfiles(context: Context, db: UceDatabase): Int {
        val mark = "migration.retired-profile.v1"
        if (db.setting(mark) != null) return 0
        val store = XrayProfileStore(context)
        val records = store.profiles().mapNotNull { parseOwnProfile(store.raw(it.id)) }.toMutableList()
        val selected = context.getSharedPreferences(ms.contour.scope.HostsVpnService.PREFS, Context.MODE_PRIVATE)
            .getString(ms.contour.scope.HostsVpnService.EXTRA_SINGBOX_ID, "").orEmpty()
        if (selected.isNotEmpty()) (KeyStore.load(context) + KeyCandidateStore.load(context))
            .firstOrNull { it.id == selected }?.let { key -> parseOwnProfile(key.link)?.let(records::add) }
        var added = 0
        db.transaction {
            added = db.insert(records)
            db.putSetting(mark, System.currentTimeMillis().toString())
        }
        return added
    }

    internal data class ProfileCopySources(val ids: List<String>, val active: String, val raw: (String) -> String,
                                                 val singMode: Boolean, val selectedSing: String)
    internal fun profileCopySources(context: Context): ProfileCopySources {
        val store = XrayProfileStore(context)
        val prefs = context.getSharedPreferences(ms.contour.scope.HostsVpnService.PREFS, Context.MODE_PRIVATE)
        val sing = prefs.getString("desiredMode", "") == ms.contour.scope.HostsVpnService.MODE_SINGBOX
        val selected = prefs.getString(ms.contour.scope.HostsVpnService.EXTRA_SINGBOX_ID, "").orEmpty()
        val selectedLink = if (!sing || selected.isBlank()) "" else (KeyStore.load(context) + KeyCandidateStore.load(context))
            .firstOrNull { it.id == selected }?.link.orEmpty()
        return ProfileCopySources(store.profiles().map { it.id }, store.info().id, store::raw, sing, selectedLink)
    }

    fun readLegacy(context: Context): LegacyData {
        val profiles = runCatching { XrayProfileStore(context).let { store -> store.profiles().map { store.raw(it.id) }.filter { it.isNotBlank() } } }.getOrDefault(emptyList())
        return LegacyData(
            KeyStore.load(context) + KeyCandidateStore.load(context), profiles,
            KeyBlocklistStore.load(context).map { it.item.link to it.reason },
            KeySettings.lastSources(context).lines().map { it.trim() }.filter { it.startsWith("http") }
        )
    }

    fun run(db: UceDatabase, registry: SourceRegistry, data: LegacyData): MigrationReport {
        var skipped = 0; var blocked = 0; var sources = 0; var added = 0
        val known = registry.all().map { it.url }.toHashSet()
        db.transaction {
            for ((link, reason) in data.blocked) {
                val record = LinkParser.parse(link, "legacy", true) ?: continue
                db.blockFingerprint(record.fingerprint, reason); blocked++
            }
            val records = ArrayList<ServerRecord>()
            // Профили пользователя идут первыми: при совпадении сохраняется признак «задан пользователем».
            for (raw in data.profiles) {
                val record = parseOwnProfile(raw)
                if (record == null) skipped++ else records += record
            }
            for (key in data.keys) {
                val record = LinkParser.parse(key.link, "keyhub", false)
                if (record == null) skipped++
                else records += record.copy(discoveredAt = key.foundAt.takeIf { it > 0 } ?: record.discoveredAt, name = key.name.ifBlank { record.name })
            }
            added = db.insert(records)
            for (url in data.userSources) if (url !in known && SourceFetcher.validUrl(url, false)) { registry.addUser("", url, null); known += url; sources++ }
            db.putSetting(MARK, System.currentTimeMillis().toString())
        }
        return MigrationReport(added, blocked, sources, skipped)
    }

    fun needed(db: UceDatabase) = db.setting(MARK) == null
}
