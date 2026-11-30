package pro.sitescope.app.uce

import android.content.Context
import pro.sitescope.app.HostsStore
import pro.sitescope.app.vpn.PacketInfo
import pro.sitescope.app.vpn.VpnSettings
import java.net.InetAddress
import java.util.Locale

/**
 * Отбор пакетов туннеля карточек для записи: в файл попадают только приложения с включённой записью.
 * DNS-запросы Android отправляет от имени системы, поэтому при записи в файл попадают DNS всех приложений туннеля.
 */
class AppPacketFilter(
    private val recorded: Set<Int>,
    /** Запись включена у всех приложений туннеля: определять владельца не нужно. */
    private val everything: Boolean,
    private val owner: (udp: Boolean, localIp: String, localPort: Int, remoteIp: String, remotePort: Int) -> Int
) {
    private class Seen(var uid: Int = -1, var tries: Int = 0)
    private val flows = object : LinkedHashMap<String, Seen>(256, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Seen>) = size > 4096
    }

    @Synchronized fun accepts(packet: ByteArray, length: Int): Boolean {
        if (recorded.isEmpty()) return false
        if (everything) return true
        val info = PacketInfo.parse(packet, length) ?: return false
        if (info.protocol != 6 && info.protocol != 17) return false
        val outgoing = isTunnel(info.src)
        val localIp = if (outgoing) info.src else info.dst
        val remoteIp = if (outgoing) info.dst else info.src
        val localPort = if (outgoing) info.srcPort else info.dstPort
        val remotePort = if (outgoing) info.dstPort else info.srcPort
        if (remotePort == 53) return true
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
        return seen.uid in recorded
    }

    private fun isTunnel(ip: String) = ip.startsWith("10.10.16.") || ip.startsWith("fc00:")

    private companion object { const val TRIES = 6 }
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

    fun load(context: Context) = AppRouteOptions(hosts(context), VpnSettings.dnsServers(context))

    /** Отпечаток общих настроек: по нему видно, что туннель надо применить заново. */
    fun signature(options: AppRouteOptions) = "${options.hosts.hashCode()}:${options.dns.hashCode()}"
}
