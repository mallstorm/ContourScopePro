package ms.contour.scope.anon.ipfs

import java.io.ByteArrayOutputStream
import java.net.URI
import java.net.URL
import java.net.URLConnection
import java.util.concurrent.TimeUnit
import javax.net.ssl.HttpsURLConnection

internal enum class IpfsGateway(val host: String) {
    PINATA("gateway.pinata.cloud"),
    FILEBASE("ipfs.filebase.io");

    fun read(cid: IpfsCid, check: () -> Unit, open: (URL) -> URLConnection): ByteArray {
        val url = URI("https://$host/ipfs/${cid.text}?format=raw").toURL()
        val c = open(url) as? HttpsURLConnection ?: throw IpfsException("Для IPFS требуется HTTPS.")
        try {
            c.connectTimeout = 12_000
            c.readTimeout = 12_000
            c.instanceFollowRedirects = false
            c.useCaches = false
            c.setRequestProperty("Accept", "application/vnd.ipld.raw")
            c.setRequestProperty("Accept-Encoding", "identity")
            check()
            val code = c.responseCode
            if (code != 200) throw IpfsException("Шлюз $host: HTTP $code.")
            val mediaType = c.contentType.orEmpty().substringBefore(';').trim()
            if (!mediaType.equals("application/vnd.ipld.raw", true) &&
                !mediaType.equals("application/octet-stream", true)) {
                throw IpfsException("Шлюз не вернул IPFS-блок.")
            }
            if (c.contentLengthLong > VerifiedIpfs.MAX_BLOCK || c.contentEncoding?.let { !it.equals("identity", true) } == true) {
                throw IpfsException("Блок слишком велик или имеет неподдерживаемое кодирование.")
            }
            return c.inputStream.use { input ->
                val out = ByteArrayOutputStream()
                val buf = ByteArray(8192)
                while (true) {
                    check()
                    val n = input.read(buf)
                    if (n < 0) break
                    if (out.size() + n > VerifiedIpfs.MAX_BLOCK) throw IpfsException("Блок слишком велик.")
                    out.write(buf, 0, n)
                }
                out.toByteArray()
            }
        } finally {
            c.disconnect()
        }
    }
}

/** Trustless block retrieval: verify before reading links; only return fully verified files. */
internal class VerifiedIpfs(
    private val read: (IpfsCid, () -> Unit) -> ByteArray,
    private val onBlock: (Int) -> Unit = {},
) {
    data class Result(val bytes: ByteArray, val name: String, val blocks: Int, val cid: String)

    fun download(address: IpfsAddress): Result {
        val session = Session()
        var current = address.root
        for (segment in address.path) {
            if (current.codec != IpfsCid.DAG_PB) throw IpfsException("В пути ожидается каталог UnixFS.")
            val node = UnixFs.parse(session.block(current))
            if (node.kind != 1) throw IpfsException("Поддерживаются только обычные каталоги UnixFS.")
            val match = node.links.filter { it.name == segment }
            if (match.size != 1) throw IpfsException("Файл не найден в каталоге или имя неоднозначно.")
            current = match.single().cid
        }
        session.append(current, 0)
        val safe = address.path.lastOrNull()?.replace(Regex("[^\\p{L}\\p{N}._ -]"), "_")
            ?.trim(' ', '.')?.take(100)?.ifBlank { null }
        return Result(session.out.toByteArray(), safe ?: "ipfs-${current.text.takeLast(12)}.bin", session.blocks, current.text)
    }

    private inner class Session {
        val out = ByteArrayOutputStream()
        private val start = System.nanoTime()
        var blocks = 0
            private set
        private var fetched = 0L

        private fun check() {
            if (Thread.currentThread().isInterrupted ||
                System.nanoTime() - start > TimeUnit.SECONDS.toNanos(60)) {
                throw IpfsException("Загрузка отменена или превышен лимит времени.")
            }
        }

        fun block(cid: IpfsCid): ByteArray {
            check()
            if (++blocks > 192) throw IpfsException("Превышен лимит числа блоков.")
            val bytes = read(cid, ::check)
            check()
            fetched += bytes.size
            if (bytes.size > MAX_BLOCK || fetched > 24L * 1024 * 1024) throw IpfsException("Превышен лимит данных.")
            cid.verify(bytes)
            onBlock(blocks)
            return bytes
        }

        private fun write(bytes: ByteArray) {
            if (bytes.size > MAX_FILE - out.size()) throw IpfsException("Файл больше 16 МиБ.")
            out.write(bytes)
        }

        fun append(cid: IpfsCid, depth: Int) {
            if (depth > 24) throw IpfsException("Слишком глубокая структура файла.")
            val bytes = block(cid)
            if (cid.codec == IpfsCid.RAW) { write(bytes); return }
            val node = UnixFs.parse(bytes)
            if (node.kind !in setOf(0, 2) || (node.kind == 0 && node.links.isNotEmpty())) {
                throw IpfsException("Ожидается файл UnixFS. Для каталога укажите имя файла в адресе.")
            }
            if (node.sizes.size != node.links.size || (node.size ?: 0) > MAX_FILE - out.size()) {
                throw IpfsException("Файл некорректен или больше 16 МиБ.")
            }
            val start = out.size()
            write(node.data)
            for ((index, link) in node.links.withIndex()) {
                val before = out.size()
                append(link.cid, depth + 1)
                if ((out.size() - before).toLong() != node.sizes[index]) throw IpfsException("Размер блока в UnixFS не совпадает.")
            }
            if (node.size != null && node.size != (out.size() - start).toLong()) throw IpfsException("Размер файла в UnixFS не совпадает.")
        }
    }

    companion object {
        const val MAX_BLOCK = 2 * 1024 * 1024
        const val MAX_FILE = 16 * 1024 * 1024
    }
}
