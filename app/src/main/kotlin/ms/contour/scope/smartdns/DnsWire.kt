package ms.contour.scope.smartdns

import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.net.InetAddress
import java.util.Locale

internal class DnsResponseError(message: String) : java.io.IOException(message)

internal object DnsWire {
    fun query(host: String, type: Int, id: Int): ByteArray = ByteArrayOutputStream().also { bytes ->
        DataOutputStream(bytes).apply {
            writeShort(id); writeShort(0x0100); writeShort(1)
            repeat(3) { writeShort(0) }
            host.split('.').forEach { label ->
                require(label.matches(Regex("[a-zA-Z0-9-]{1,63}")))
                val ascii = label.toByteArray(Charsets.US_ASCII)
                writeByte(ascii.size); write(ascii)
            }
            writeByte(0); writeShort(type); writeShort(1)
        }
    }.toByteArray()

    fun addresses(data: ByteArray, host: String, type: Int, id: Int): List<InetAddress> {
        fun fail(s: String): Nothing = throw DnsResponseError(s)
        fun u8(p: Int): Int = if (p in data.indices) data[p].toInt() and 255 else fail("Неполный DNS-ответ")
        fun u16(p: Int) = u8(p) * 256 + u8(p + 1)
        fun name(start: Int): Pair<String, Int> {
            var p = start
            var resume = -1
            val labels = mutableListOf<String>()
            val visited = mutableSetOf<Int>()
            var chars = 0
            while (visited.add(p) && visited.size <= 128) {
                val size = u8(p)
                if (size == 0) return labels.joinToString(".").lowercase(Locale.ROOT) to if (resume < 0) p + 1 else resume
                if (size and 192 == 192) {
                    if (resume < 0) resume = p + 2
                    p = (size and 63) * 256 + u8(p + 1)
                } else {
                    if (size > 63 || p + 1 + size > data.size) fail("Повреждённое DNS-имя")
                    chars += size + 1
                    if (chars > 254) fail("Слишком длинное DNS-имя")
                    labels += String(data, p + 1, size, Charsets.US_ASCII)
                    p += size + 1
                }
            }
            fail("Цикл указателей в DNS-ответе")
        }
        val flags = u16(2)
        if (u16(0) != id || flags and 0xf800 != 0x8000 || flags and 0x0200 != 0 || u16(4) != 1) fail("Некорректный DNS-ответ")
        val (qname, afterName) = name(12)
        if (qname != host.lowercase(Locale.ROOT) || u16(afterName) != type || u16(afterName + 2) != 1) fail("DNS ответил на другой запрос")
        val rcode = flags and 15
        if (rcode != 0) fail(if (rcode == 3) "DNS: NXDOMAIN" else "DNS: RCODE $rcode")
        var p = afterName + 4
        val aliases = mutableMapOf<String, String>()
        val answers = mutableListOf<Pair<String, InetAddress>>()
        val count = u16(6)
        if (count > 512) fail("Слишком много DNS-записей")
        repeat(count) {
            val (owner, header) = name(p)
            val rrType = u16(header)
            val rrClass = u16(header + 2)
            val length = u16(header + 8)
            val start = header + 10
            val end = start + length
            if (end > data.size) fail("Обрезанная DNS-запись")
            if (rrClass == 1 && rrType == 5) {
                val (alias, next) = name(start)
                if (next != end) fail("Повреждённый CNAME")
                aliases[owner] = alias
            }
            if (rrClass == 1 && rrType == type && ((type == 1 && length == 4) || (type == 28 && length == 16))) {
                answers += owner to InetAddress.getByAddress(data.copyOfRange(start, end))
            }
            p = end
        }
        val valid = mutableSetOf<String>()
        var current: String? = qname
        while (current != null && valid.add(current) && valid.size <= 16) current = aliases[current]
        return answers.filter { it.first in valid }.map { it.second }.distinct()
    }
}
