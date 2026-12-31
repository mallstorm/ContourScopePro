package ms.contour.scope.network

import java.io.IOException
import java.net.Inet4Address
import java.net.Inet6Address
import java.net.InetAddress

/** Публичные источники не могут направить приложение на loopback, служебные и частные адреса. */
object AddressGuard {
    class BlockedAddress(message: String) : IOException(message)

    fun isPublic(address: InetAddress): Boolean {
        if (address.isAnyLocalAddress || address.isLoopbackAddress || address.isLinkLocalAddress ||
            address.isSiteLocalAddress || address.isMulticastAddress) return false
        val b = address.address.map { it.toInt() and 0xff }
        if (address is Inet4Address) return isPublicV4(b)
        if (address is Inet6Address) {
            if (b[0] and 0xfe == 0xfc) return false                       // fc00::/7
            if (b[0] == 0xfe && b[1] and 0xc0 == 0x80) return false        // fe80::/10
            if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8) return false
            // IPv4-mapped / compatible / NAT64: проверяется вложенный IPv4.
            val prefixZero = b.take(10).all { it == 0 }
            if (prefixZero) return isPublicV4(b.takeLast(4))
            if (b[0] == 0 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b) return isPublicV4(b.takeLast(4))
            if (b[0] == 0x20 && b[1] == 0x02) return isPublicV4(b.subList(2, 6))
            return true
        }
        return false
    }

    private fun isPublicV4(b: List<Int>): Boolean = !(
        b[0] == 0 || b[0] == 10 || b[0] == 127 || b[0] >= 224 ||
            (b[0] == 100 && b[1] in 64..127) || (b[0] == 169 && b[1] == 254) ||
            (b[0] == 172 && b[1] in 16..31) || (b[0] == 192 && b[1] == 168) ||
            (b[0] == 192 && b[1] == 0 && (b[2] == 0 || b[2] == 2)) ||
            (b[0] == 198 && b[1] in 18..19) || (b[0] == 198 && b[1] == 51 && b[2] == 100) ||
            (b[0] == 203 && b[1] == 0 && b[2] == 113))

    /** Разрешает имя и проверяет каждый полученный адрес; подключаться следует именно к возвращённому. */
    fun resolve(host: String, userProvided: Boolean, resolver: (String) -> Array<InetAddress> = InetAddress::getAllByName): InetAddress =
        resolveAll(host,userProvided,resolver).first()

    fun resolveAll(host: String, userProvided: Boolean, resolver: (String) -> Array<InetAddress> = InetAddress::getAllByName): List<InetAddress> {
        val all = resolver(host.trim('[', ']'))
        if (all.isEmpty()) throw java.net.UnknownHostException(host)
        if (!userProvided && all.any { !isPublic(it) }) throw BlockedAddress("Частный или служебный адрес из публичного источника заблокирован")
        return all.distinct().sortedBy { if(it is Inet4Address)0 else 1 }
    }

    /** Защита от циклической маршрутизации: внешний сервер не может быть нашим же локальным шлюзом. */
    fun isLoop(host: String, port: Int, localPorts: Set<Int>): Boolean {
        val h = host.trim('[', ']').lowercase()
        val local = h == "localhost" || h == "::1" || h == "0.0.0.0" || h == "::" || h.startsWith("127.")
        return local && port in localPorts
    }
}
