package ms.contour.scope

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** geosite.dat — protobuf: любое изменение байтов внутри (например, замена названия) ломает длины записей. */
class GeositeIntegrityTest {
    private val bytes = File("src/main/assets/geosite.dat").readBytes()

    private class Reader(val b: ByteArray, var i: Int = 0, val end: Int = b.size) {
        fun more() = i < end
        fun varint(): Int {
            var shift = 0; var r = 0
            while (true) { val x = b[i++].toInt() and 0xff; r = r or ((x and 0x7f) shl shift); shift += 7; if (x < 0x80) return r; check(shift < 35) }
        }
        /** Возвращает (поле, начало, конец) вложенной записи; числа пропускает. */
        fun next(): Triple<Int, Int, Int>? {
            val key = varint(); val field = key shr 3
            return when (key and 7) {
                0 -> { varint(); Triple(field, -1, -1) }
                2 -> { val n = varint(); check(n >= 0 && i + n <= end) { "длина записи выходит за границы на $i" }; val s = i; i += n; Triple(field, s, s + n) }
                else -> error("неверный тип поля на $i")
            }
        }
    }

    private fun categories(): Map<String, Int> {
        val out = LinkedHashMap<String, Int>()
        val top = Reader(bytes)
        while (top.more()) {
            val (f, s, e) = top.next()!!
            assertEquals(1, f)
            val site = Reader(bytes, s, e); var code = ""; var domains = 0
            while (site.more()) {
                val (f2, s2, e2) = site.next()!!
                if (f2 == 1) code = String(bytes, s2, e2 - s2)
                if (f2 == 2) {
                    domains++
                    val d = Reader(bytes, s2, e2); var value = ""
                    while (d.more()) { val (f3, s3, e3) = d.next()!!; if (f3 == 2) value = String(bytes, s3, e3 - s3) }
                    assertTrue("пустой домен в $code", value.isNotEmpty())
                }
            }
            out[code] = domains
        }
        return out
    }

    @Test fun everyCategoryParsesToTheEnd() {
        val c = categories()
        assertEquals(1513, c.size)
        for (name in listOf("PRIVATE", "CATEGORY-ADS", "INSTAGRAM", "YOUTUBE", "TELEGRAM", "GOOGLE"))
            assertTrue("нет категории $name", (c[name] ?: 0) > 0)
    }

    /** Файл — чужие данные v2fly: менять его вручную или массовой заменой строк нельзя. Обновление — новая контрольная сумма. */
    @Test fun fileMatchesPinnedChecksum() {
        val sum = java.security.MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }
        assertEquals("388e0ce14579405a2a3cb64e36c6283d6ef926c8693d62aadad67dd48e64a85b", sum)
    }
}
