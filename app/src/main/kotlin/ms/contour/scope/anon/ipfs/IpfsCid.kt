package ms.contour.scope.anon.ipfs

import java.io.IOException
import java.math.BigInteger
import java.security.MessageDigest
import java.util.Locale

internal class IpfsException(message: String) : IOException(message)

internal class IpfsCid private constructor(val codec: Int, private val digest: ByteArray) {
    val text = "b" + base32(byteArrayOf(1, codec.toByte(), 0x12, 32) + digest)

    fun verify(data: ByteArray) {
        if (!MessageDigest.isEqual(digest, MessageDigest.getInstance("SHA-256").digest(data))) {
            throw IpfsException("Содержимое не соответствует CID.")
        }
    }

    companion object {
        const val RAW = 0x55
        const val DAG_PB = 0x70
        private const val B32 = "abcdefghijklmnopqrstuvwxyz234567"
        private const val B58 = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz"

        fun parse(text: String): IpfsCid {
            return when {
                text.startsWith("Qm") && text.length == 46 -> {
                    val bytes = decode58(text)
                    fromBytes(bytes)
                }
                (text.startsWith('b') || text.startsWith('B')) && text.length == 59 ->
                    fromBytes(decode32(text.substring(1).lowercase(Locale.ROOT)))
                else -> throw IpfsException("Нужен CIDv0 или CIDv1 (base32, SHA-256).")
            }
        }

        fun fromBytes(bytes: ByteArray): IpfsCid = when {
            bytes.size == 34 && bytes[0] == 0x12.toByte() && bytes[1] == 32.toByte() ->
                IpfsCid(DAG_PB, bytes.copyOfRange(2, 34))
            bytes.size == 36 && bytes[0] == 1.toByte() && bytes[1].toInt() in setOf(RAW, DAG_PB) &&
                bytes[2] == 0x12.toByte() && bytes[3] == 32.toByte() ->
                IpfsCid(bytes[1].toInt(), bytes.copyOfRange(4, 36))
            else -> throw IpfsException("Этот кодек или алгоритм CID не поддерживается.")
        }

        private fun decode58(s: String): ByteArray {
            var n = BigInteger.ZERO
            val base = BigInteger.valueOf(58)
            for (c in s) {
                val i = B58.indexOf(c)
                if (i < 0) throw IpfsException("Недопустимый символ CIDv0.")
                n = n.multiply(base).add(BigInteger.valueOf(i.toLong()))
            }
            val bytes = n.toByteArray()
            return if (bytes.size > 1 && bytes[0] == 0.toByte()) bytes.copyOfRange(1, bytes.size) else bytes
        }

        private fun decode32(s: String): ByteArray {
            val bytes = ByteArray(s.length * 5 / 8)
            var bits = 0
            var buffer = 0
            var out = 0
            for (c in s) {
                val i = B32.indexOf(c)
                if (i < 0) throw IpfsException("Недопустимый символ CIDv1.")
                buffer = (buffer shl 5) or i
                bits += 5
                if (bits >= 8) {
                    bits -= 8
                    bytes[out++] = (buffer ushr bits).toByte()
                    buffer = buffer and ((1 shl bits) - 1)
                }
            }
            if (buffer != 0) throw IpfsException("Неканоничный CIDv1.")
            return bytes
        }

        private fun base32(bytes: ByteArray): String = buildString {
            var bits = 0
            var buffer = 0
            for (b in bytes) {
                buffer = (buffer shl 8) or (b.toInt() and 255)
                bits += 8
                while (bits >= 5) {
                    bits -= 5
                    append(B32[(buffer ushr bits) and 31])
                }
                buffer = buffer and ((1 shl bits) - 1)
            }
            if (bits != 0) append(B32[(buffer shl (5 - bits)) and 31])
        }
    }
}

internal data class IpfsAddress(val root: IpfsCid, val path: List<String>) {
    companion object {
        fun parse(input: String): IpfsAddress {
            val s = input.trim()
            if (s.length !in 1..2048 || s.any { it.isISOControl() || it in "\\?#" }) {
                throw IpfsException("Вставьте CID или адрес ipfs://CID/путь.")
            }
            val path = s.removePrefix("ipfs://").removePrefix("/ipfs/").split('/')
            if (path.size > 17) throw IpfsException("Слишком глубокий путь.")
            return IpfsAddress(IpfsCid.parse(path[0]), path.drop(1).map(::decodePath))
        }

        private fun decodePath(s: String): String {
            val value = try {
                java.net.URLDecoder.decode(s.replace("+", "%2B"), "UTF-8")
            } catch (_: IllegalArgumentException) {
                throw IpfsException("Некорректный путь.")
            }
            if (value.length !in 1..255 || value == "." || value == ".." ||
                value.any { it.isISOControl() || it in "/\\\uFFFD" }) throw IpfsException("Некорректный путь.")
            return value
        }
    }
}
