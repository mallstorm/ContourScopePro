package ms.contour.scope.anon.ipfs

import java.nio.ByteBuffer
import java.nio.charset.CodingErrorAction

/** Bounded subset of DAG-PB and UnixFS. HAMT, metadata and symlinks are not traversed. */
internal object UnixFs {
    data class Link(val name: String, val cid: IpfsCid)
    data class Node(val kind: Int, val data: ByteArray, val size: Long?, val sizes: List<Long>, val links: List<Link>)

    fun parse(bytes: ByteArray): Node {
        val pb = Pb(bytes)
        var metadata: ByteArray? = null
        val links = ArrayList<Link>()
        pb.fields { field, wire ->
            when {
                field == 1 && wire == 2 && metadata == null -> metadata = pb.bytes()
                field == 2 && wire == 2 && links.size < 192 -> links += parseLink(pb.bytes())
                field == 1 || field == 2 -> invalid()
                else -> pb.skip(wire)
            }
        }
        val unix = Pb(metadata ?: invalid())
        var kind: Int? = null
        var data: ByteArray? = null
        var size: Long? = null
        val sizes = ArrayList<Long>()
        fun add(value: Long) { if (sizes.size >= 192) invalid(); sizes += value }
        unix.fields { field, wire ->
            when {
                field == 1 && wire == 0 && kind == null -> kind = unix.varint().takeIf { it in 0..5 }?.toInt() ?: invalid()
                field == 2 && wire == 2 && data == null -> data = unix.bytes()
                field == 3 && wire == 0 && size == null -> size = unix.varint()
                field == 4 && wire == 0 -> add(unix.varint())
                field == 4 && wire == 2 -> {
                    val packed = Pb(unix.bytes())
                    while (!packed.done) add(packed.varint())
                }
                field in 1..4 -> invalid()
                else -> unix.skip(wire)
            }
        }
        return Node(kind ?: invalid(), data ?: byteArrayOf(), size, sizes, links)
    }

    private fun parseLink(bytes: ByteArray): Link {
        val pb = Pb(bytes)
        var cid: IpfsCid? = null
        var name: String? = null
        pb.fields { field, wire ->
            when {
                field == 1 && wire == 2 && cid == null -> cid = IpfsCid.fromBytes(pb.bytes())
                field == 2 && wire == 2 && name == null -> {
                    val raw = pb.bytes()
                    if (raw.size > 1024) invalid()
                    name = try {
                        Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT)
                            .decode(ByteBuffer.wrap(raw)).toString()
                    } catch (_: java.nio.charset.CharacterCodingException) { invalid() }
                }
                field == 1 || field == 2 -> invalid()
                else -> pb.skip(wire)
            }
        }
        return Link(name.orEmpty(), cid ?: invalid())
    }

    private class Pb(private val input: ByteArray) {
        private var i = 0
        val done get() = i == input.size

        fun varint(): Long {
            var n = 0L
            for (j in 0..8) {
                if (i >= input.size) invalid()
                val b = input[i++].toInt() and 255
                n = n or ((b and 127).toLong() shl (7 * j))
                if ((b and 128) == 0) return n
            }
            invalid()
        }

        fun fields(handle: (Int, Int) -> Unit) {
            while (!done) {
                val tag = varint()
                val field = tag ushr 3
                if (field !in 1..536870911) invalid()
                handle(field.toInt(), (tag and 7).toInt())
            }
        }

        private fun length(): Int {
            val n = varint()
            if (n > input.size - i) invalid()
            return n.toInt()
        }

        fun bytes(): ByteArray {
            val n = length()
            return input.copyOfRange(i, i + n).also { i += n }
        }

        private fun advance(n: Int) { if (n > input.size - i) invalid(); i += n }

        fun skip(wire: Int) {
            when (wire) {
                0 -> varint()
                1 -> advance(8)
                2 -> { val n = length(); advance(n) }
                5 -> advance(4)
                else -> invalid()
            }
        }
    }

    private fun invalid(): Nothing = throw IpfsException("Некорректная структура UnixFS.")
}
