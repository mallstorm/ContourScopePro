package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.HostsStore
import ms.contour.scope.vpn.DnsMessage
import ms.contour.scope.vpn.PacketInfo
import ms.contour.scope.vpn.VpnSettings
import java.net.InetAddress
import java.util.Locale
import kotlin.math.abs

/**
 * Отбор пакетов туннеля карточек для записи: в файл попадают только приложения с включённой записью.
 *
 * DNS-запрос Android может отправить от имени системы. Если по владельцу соединения приложение не узнать,
 * обмен придерживается в памяти и попадает в файл, только когда записываемое приложение открывает
 * соединение по адресу из ответа (вместе с парным запросом A/AAAA того же имени). Остальное отбрасывается.
 * Общий адрес CDN может привести в файл чужой запрос, а запрос без соединения в файл не попадёт.
 */
class AppPacketFilter(
    private val recorded: Set<Int>,
    /** Все приложения туннеля карточек: запрос приложения без записи отбрасывается сразу. */
    private val tunnel: Set<Int>,
    private val owner: (udp: Boolean, localIp: String, localPort: Int, remoteIp: String, remotePort: Int) -> Int
) {
    private class Seen(var uid: Int = -1, var tries: Int = 0, var matched: Boolean = false)
    private class Held(val data: ByteArray, val time: Long)
    private class Lookup(val name: String, val time: Long, val addresses: List<String>, val packets: List<Held>)

    private val everything = recorded.containsAll(tunnel)
    private val flows = lru<String, Seen>(4096)
    private val queries = lru<String, Held>(HELD)
    private val lookups = ArrayDeque<Lookup>()

    private fun <K, V> lru(limit: Int): LinkedHashMap<K, V> = object : LinkedHashMap<K, V>(256, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<K, V>) = size > limit
    }

    /** Забывает придержанные DNS: новая запись не получает пакеты, пришедшие до неё. */
    @Synchronized fun forget() { queries.clear(); lookups.clear() }

    /** Передаёт в [write] всё, что пора записать: сначала освобождённые DNS-пакеты, затем сам пакет. */
    @Synchronized fun offer(packet: ByteArray, length: Int, now: Long, write: (ByteArray, Int, Long) -> Unit) {
        if (recorded.isEmpty()) return
        if (everything) { write(packet, length, now); return }
        val info = PacketInfo.parse(packet, length) ?: return
        if (info.protocol != 6 && info.protocol != 17) return
        val outgoing = isTunnel(info.src)
        val localIp = if (outgoing) info.src else info.dst
        val remoteIp = if (outgoing) info.dst else info.src
        val localPort = if (outgoing) info.srcPort else info.dstPort
        val remotePort = if (outgoing) info.dstPort else info.srcPort
        val udp = info.protocol == 17
        val key = "$udp $localIp $localPort $remoteIp $remotePort"
        // Новый SYN — новое соединение: прежний владелец той же пары адресов не переносится.
        val l4 = if (info.version == 4) (packet[0].toInt() and 15) * 4 else 40
        if (!udp && outgoing && length > l4 + 13 && (packet[l4 + 13].toInt() and 0x12) == 0x02) flows.remove(key)
        val seen = flows.getOrPut(key) { Seen() }
        if (seen.uid < 0 && seen.tries < TRIES) {
            seen.tries++
            seen.uid = owner(udp, localIp, localPort, remoteIp, remotePort)
        }
        val dns = udp && remotePort == 53
        if (seen.uid in recorded) {
            if (!dns && !seen.matched) { seen.matched = true; release(remoteIp, now, write) }
            write(packet, length, now)
        } else if (dns && seen.uid !in tunnel) {
            hold(packet, length, info.payloadOffset, outgoing, "$localIp $localPort $remoteIp", now)
        }
    }

    private fun hold(packet: ByteArray, length: Int, offset: Int, outgoing: Boolean, pair: String, now: Long) {
        val message = DnsMessage.parse(packet, offset, length) ?: return
        val key = "$pair ${PacketInfo.u16(packet, offset)} ${message.name}"
        val held = Held(packet.copyOf(length), now)
        if (outgoing && !message.response) { queries[key] = held; return }
        if (outgoing || !message.response) return
        val query = queries.remove(key)
        expire(now)
        while (lookups.size >= HELD) lookups.removeFirst()
        lookups.addLast(Lookup(message.name, query?.time ?: now, message.addresses, listOfNotNull(query, held)))
    }

    private fun release(address: String, now: Long, write: (ByteArray, Int, Long) -> Unit) {
        expire(now)
        val hits = lookups.filter { address in it.addresses }
        if (hits.isEmpty()) return
        val ready = lookups.filter { l -> hits.any { it === l || it.name == l.name && abs(it.time - l.time) <= PAIR_MS } }
        lookups.removeAll(ready.toSet())
        ready.flatMap { it.packets }.sortedBy { it.time }.forEach { write(it.data, it.data.size, it.time) }
    }

    private fun expire(now: Long) {
        while (lookups.isNotEmpty() && now - lookups.first().time > KEEP_MS) lookups.removeFirst()
    }

    // Только адрес самого телефона в туннеле: DNS туннеля живёт в той же подсети, и по префиксу
    // его ответы выглядели бы исходящими.
    private fun isTunnel(ip: String) = ip == "10.10.16.1" || ip.startsWith("fc00:")

    private companion object {
        const val TRIES = 6
        const val HELD = 512
        const val KEEP_MS = 5 * 60_000L
        const val PAIR_MS = 2_000L
    }
}

/** «Свои адреса» и DNS из раздела VPN: действуют и в карточках приложений, с сервером и без. */
object AppRouteEnv {
    fun hosts(context: Context): Map<String, List<String>> = runCatching {
        val store = HostsStore(context)
        val profile = store.activeProfile() ?: return@runCatching emptyMap<String, List<String>>()
        val map = LinkedHashMap<String, MutableList<String>>()
        store.entries(profile.id).filter { it.enabled }.forEach { entry ->
            val address = runCatching { InetAddress.getByName(entry.address).hostAddress }.getOrNull() ?: return@forEach
            entry.hostnames.forEach { host ->
                val list = map.getOrPut(host.lowercase(Locale.US)) { mutableListOf() }
                if (address !in list) list += address
            }
        }
        map as Map<String, List<String>>
    }.getOrDefault(emptyMap())

    private const val INHERIT = "approutes.inherit_dns_hosts"
    fun inherit(db: UceDatabase) = db.setting(INHERIT) != "0"
    fun setInherit(db: UceDatabase, enabled: Boolean) = db.putSetting(INHERIT, if (enabled) "1" else "0")

    fun load(context: Context, db: UceDatabase): AppRouteOptions =
        if (inherit(db)) AppRouteOptions(hosts(context), VpnSettings.dnsServers(context))
        else AppRouteOptions(emptyMap(), emptyList())

    /** Отпечаток общих настроек: по нему видно, что туннель надо применить заново. */
    fun signature(options: AppRouteOptions) = "${options.hosts.hashCode()}:${options.dns.hashCode()}"
    fun runtimeSignature(options: AppRouteOptions) = signature(options) + ":" + options.smartDns.hashCode()
}


/** Не приписываем UID одному из нескольких пакетов, даже если только один выбран в карточке. */
internal object AppAdUidPolicy {
    fun uniquePackage(selected: Collection<String>, installed: Collection<String>?): String? =
        installed?.distinct()?.singleOrNull()?.takeIf { it in selected }

    /** Keep the common route/server but group by the effective ad policy of each uniquely identified UID. */
    fun groups(owner: Map<Int, AppRoute>, current: Map<String, Long>, adPackages: Map<Int, String>) =
        owner.entries.groupBy { (uid, card) ->
            val server = current.getValue(card.id)
            val blocks = adPackages[uid]?.let(card::effectiveAds).orEmpty()
            val sites = if (card.smartDns == null && card.siteRuleActive && card.siteServer != server) SiteKey(card.sites, card.siteServer, blocks)
                else SiteKey(emptyList(), 0L, blocks, card.smartDns != null, card.smartDns?.copy(automaticDomains = null))
            Triple(server, card.decrypt, sites)
        }.entries.toList()

    /** One card can have several UID-specific exits; report the worst result, not the last result. */
    fun combineHealth(checks: List<CardHealth>): CardHealth {
        val first = checks.first()
        val ok = when {
            checks.any { it.ok == false } -> false
            checks.any { it.ok == null } -> null
            else -> true
        }
        return first.copy(ok = ok, text = checks.distinctBy { it.text }.joinToString(" · ") { it.text },
            checkedAt = checks.maxOf { it.checkedAt })
    }
}

/** Дополнительные наблюдения: только явный DNS/HTTP Host из исходящего пакета с доказанным UID.
 * DNS от системного резолвера и совпадение адреса CDN не позволяют приписать имя приложению.
 * Не сохраняем URL, заголовки, содержимое или сам пакет. */
internal object AppAdPacketEvidence {
    fun observe(packet: ByteArray, length: Int, owner: (Boolean, String, Int, String, Int) -> AppAdScope?) {
        val evidence = runCatching { extract(packet, length) }.getOrNull() ?: return
        val (info, host) = evidence
        val pkg = owner(info.protocol == 17, info.src, info.srcPort, info.dst, info.dstPort) ?: return
        AppDomains.record(pkg, host)
    }

    internal fun extract(packet: ByteArray, length: Int): Pair<PacketInfo, String>? {
        if (length !in 28..packet.size) return null
        // The ordinary data path exits before allocating IP strings or inspecting payload.
        val version = (packet[0].toInt() and 255) shr 4
        val offset = when (version) {
            4 -> (packet[0].toInt() and 15) * 4
            6 -> 40
            else -> return null
        }
        if (offset < 20 || offset + 8 > length) return null
        val protocol = packet[if (version == 4) 9 else 6].toInt() and 255
        if (protocol == 17) {
            if (PacketInfo.u16(packet, offset + 2) != 53) return null
        } else if (protocol == 6) {
            if (offset + 20 > length) return null
            val payload = offset + ((packet[offset + 12].toInt() and 0xf0) shr 4) * 4
            if (payload < offset + 20 || payload + 16 > length ||
                packet[payload].toInt().toChar() !in 'A'..'Z') return null
        } else return null
        val info = PacketInfo.parse(packet, length) ?: return null
        // The actual local TUN addresses, not every peer in the subnet.
        if (info.src != "10.10.16.1" && info.src != "fc00:0:0:0:10:10:16:1" && info.src != "fc00::10:10:16:1") return null
        val l4 = if (info.version == 4) {
            if (PacketInfo.u16(packet, 6) and 0x3fff != 0) return null
            (packet[0].toInt() and 15) * 4
        } else 40
        if (info.payloadOffset !in l4..length) return null
        val raw = when {
            info.protocol == 17 && info.dstPort == 53 && l4 + 8 <= length -> {
                val udpLength = PacketInfo.u16(packet, l4 + 4)
                if (udpLength < 20 || l4 + udpLength > length || info.payloadOffset != l4 + 8) return null
                DnsMessage.parse(packet, info.payloadOffset, l4 + udpLength)?.takeUnless { it.response }?.name
            }
            info.protocol == 6 && l4 + 20 <= length && info.payloadOffset >= l4 + 20 -> {
                val size = minOf(length - info.payloadOffset, 8192)
                if (size < 16 || packet[info.payloadOffset].toInt().toChar() !in 'A'..'Z') return null
                val header = String(packet, info.payloadOffset, size, Charsets.ISO_8859_1)
                val end = header.indexOf("\r\n\r\n")
                if (end < 0) return null
                val lines = header.substring(0, end).split("\r\n")
                if (lines.firstOrNull()?.matches(Regex("(GET|POST|HEAD|PUT|DELETE|OPTIONS|PATCH|CONNECT) [^ ]+ HTTP/1\\.[01]")) != true) return null
                val hosts = lines.drop(1).filter { it.substringBefore(':').equals("Host", true) }
                val value = hosts.singleOrNull()?.substringAfter(':')?.trim() ?: return null
                val name = value.substringBefore(':')
                if (value != name && (value.substringAfter(':').toIntOrNull() ?: 0) !in 1..65535) return null
                name
            }
            else -> null
        } ?: return null
        val host = AdDomains.normalize(raw) ?: return null
        return info to host
    }
}
