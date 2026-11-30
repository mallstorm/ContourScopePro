package pro.sitescope.app.uce

import android.content.Context
import pro.sitescope.app.XrayProfileStore
import pro.sitescope.app.keys.KeyBlocklistStore
import pro.sitescope.app.keys.KeyCandidateStore
import pro.sitescope.app.keys.KeyItem
import pro.sitescope.app.keys.KeySettings
import pro.sitescope.app.keys.KeyStore

data class LegacyData(
    val keys: List<KeyItem>, val profiles: List<String>, val blocked: List<Pair<String, String>>, val userSources: List<String>
)

data class MigrationReport(val servers: Int, val blocked: Int, val sources: Int, val skipped: Int)

/** Перенос выполняется одной транзакцией, повторяемо; исходные файлы и настройки не изменяются. */
object Migration {
    private const val MARK = "migration.v1"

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
                val link = if (raw.startsWith("httpproxy://")) "http://" + raw.substringAfter("://") else raw
                val record = LinkParser.parse(link, "vpn-profiles", true)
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
