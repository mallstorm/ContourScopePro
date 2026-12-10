package ms.contour.scope.anon.ipfs

import java.io.ByteArrayOutputStream
import java.security.MessageDigest
import org.junit.Assert.*
import org.junit.Test

class VerifiedIpfsTest {
    private val publicRaw = "bafkreif2pall7dybz7vecqka3zo24irdwabwdi4wc55jznaq75q7eaavvu"
    private val v0 = "QmYwAPJzv5CZsnAzt8auVZRnLrG6mi3AJFSKScUbz4T8v4"

    @Test fun readsVerifiedRawBlock() {
        val r = VerifiedIpfs({ cid, _ ->
            assertEquals(publicRaw, cid.text); "abc".toByteArray()
        }).download(IpfsAddress.parse("ipfs://$publicRaw"))
        assertEquals("abc", r.bytes.decodeToString())
        assertEquals(1, r.blocks)
    }

    @Test fun acceptsCidVersionZeroAndCanonicalizesTheDagCodec() {
        assertEquals(IpfsCid.DAG_PB, IpfsCid.parse(v0).codec)
        val v1 = IpfsCid.parse(v0).text
        assertEquals(v1, IpfsCid.parse(v1.uppercase()).text)
        assertEquals(v1, IpfsAddress.parse("/ipfs/$v0/Read%20me.txt").root.text)
    }

    @Test fun rejectsUnsupportedAddressBeforeNetwork() {
        for (s in listOf("https://example.org/ipfs/$publicRaw", "ipns://$publicRaw",
            "ipfs://$publicRaw/%2e%2e", "ipfs://$publicRaw/%2Ffoo", "$publicRaw#frag",
            publicRaw.dropLast(1) + 'v', "$publicRaw/file?format=raw")) {
            assertThrows(s, IpfsException::class.java) { IpfsAddress.parse(s) }
        }
    }

    @Test fun cannotReturnTamperedRawBytes() {
        assertThrows(IpfsException::class.java) {
            VerifiedIpfs({ _, _ -> "abd".toByteArray() }).download(IpfsAddress.parse(publicRaw))
        }
    }

    @Test fun resolvesDirectoryAndAssemblesTwoVerifiedChunksInOrder() {
        val fixture = fixture()
        val result = VerifiedIpfs({ cid, _ -> fixture.blocks.getValue(cid.text) })
            .download(IpfsAddress.parse("ipfs://${fixture.root}/a+b.txt"))
        assertArrayEquals("Hello world!".toByteArray(), result.bytes)
        assertEquals(4, result.blocks)
        assertEquals("a_b.txt", result.name)
    }

    @Test fun tamperedChildDoesNotReturnPartialFile() {
        val fixture = fixture()
        val client = VerifiedIpfs({ cid, _ ->
            val bytes = fixture.blocks.getValue(cid.text)
            if (bytes.decodeToString() == "world!") "oops!!".toByteArray() else bytes
        })
        assertThrows(IpfsException::class.java) { client.download(IpfsAddress.parse("${fixture.root}/a+b.txt")) }
    }

    @Test fun aDirectoryIsNotExportedAsAFile() {
        val fixture = fixture()
        assertThrows(IpfsException::class.java) {
            VerifiedIpfs({ cid, _ -> fixture.blocks.getValue(cid.text) }).download(IpfsAddress.parse(fixture.root))
        }
    }

    @Test fun authenticButUnsupportedUnixFsTypesAndMalformedMetadataAreRejected() {
        for (block in listOf(field(1, number(1, 4)), field(1, byteArrayOf(8, 0xff.toByte())), byteArrayOf(0x0a, 0x0f))) {
            val cid = IpfsCid.fromBytes(binary(IpfsCid.DAG_PB, block))
            assertThrows(IpfsException::class.java) {
                VerifiedIpfs({ _, _ -> block }).download(IpfsAddress.parse(cid.text))
            }
        }
    }

    @Test fun limitsOversizedBlock() {
        assertThrows(IpfsException::class.java) {
            VerifiedIpfs({ _, _ -> ByteArray(VerifiedIpfs.MAX_BLOCK + 1) }).download(IpfsAddress.parse(publicRaw))
        }
    }

    @Test fun rejectsIncorrectLogicalSizeEvenWithValidHashes() {
        val child = "abc".toByteArray()
        val childBinary = binary(IpfsCid.RAW, child)
        val root = field(1, number(1, 2) + number(3, 4) + number(4, 4)) +
            field(2, field(1, childBinary))
        val id = IpfsCid.fromBytes(binary(IpfsCid.DAG_PB, root))
        val r = VerifiedIpfs({ c, _ -> if (c.text == id.text) root else child })
        assertThrows(IpfsException::class.java) { r.download(IpfsAddress.parse(id.text)) }
    }

    private data class Fixture(val root: String, val blocks: Map<String, ByteArray>)

    private fun fixture(): Fixture {
        val blocks = mutableMapOf<String, ByteArray>()
        fun add(codec: Int, bytes: ByteArray): ByteArray = binary(codec, bytes).also { blocks[IpfsCid.fromBytes(it).text] = bytes }
        fun link(id: ByteArray, name: String = "") = field(2, field(1, id) + field(2, name.toByteArray()))
        val a = add(IpfsCid.RAW, "Hello ".toByteArray())
        val b = add(IpfsCid.RAW, "world!".toByteArray())
        val file = add(IpfsCid.DAG_PB, field(1, number(1, 2) + number(3, 12) + number(4, 6) + number(4, 6)) + link(a) + link(b))
        val dir = add(IpfsCid.DAG_PB, field(1, number(1, 1)) + link(file, "a+b.txt"))
        return Fixture(IpfsCid.fromBytes(dir).text, blocks)
    }

    private fun binary(codec: Int, bytes: ByteArray) = byteArrayOf(1, codec.toByte(), 0x12, 32) +
        MessageDigest.getInstance("SHA-256").digest(bytes)

    private fun number(tag: Int, n: Int) = byteArrayOf((tag * 8).toByte()) + varint(n)
    private fun field(tag: Int, x: ByteArray) = byteArrayOf((tag * 8 + 2).toByte()) + varint(x.size) + x

    private fun varint(value: Int): ByteArray {
        val out = ByteArrayOutputStream()
        var n = value
        while (n >= 128) {
            out.write((n and 127) or 128)
            n = n ushr 7
        }
        out.write(n)
        return out.toByteArray()
    }
}
