package ms.contour.scope.anon

import ms.contour.scope.network.Socks5
import org.json.JSONObject
import java.io.IOException
import java.io.InputStream
import java.net.InetSocketAddress
import java.net.Socket
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

/** Listener handshake is local only; no DNS or external diagnostic traffic is sent. */
internal object LoopbackSocksHealth {
    fun acceptsNoAuth(port: Int, timeoutMs: Int = 450): Boolean {
        if (port !in 1..65535) return false
        return runCatching {
            Socket().use {
                it.soTimeout = timeoutMs
                it.connect(InetSocketAddress("127.0.0.1", port), timeoutMs)
                it.getOutputStream().apply { write(byteArrayOf(5, 1, 0)); flush() }
                val input = it.getInputStream()
                input.read() == 5 && input.read() == 0
            }
        }.getOrDefault(false)
    }
}

/** No direct fallback. SOCKS receives the hostname and the TLS peer must authenticate it. */
internal object TorHealthProbe {
    private const val HOST = "check.torproject.org"

    fun check(proxyHost: String, port: Int): Boolean =
        Socks5.connect(proxyHost, port, HOST, 443, 40_000).use { raw ->
            val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
            (factory.createSocket(raw, HOST, 443, true) as SSLSocket).use { tls ->
                tls.soTimeout = 40_000
                tls.sslParameters = tls.sslParameters.apply { endpointIdentificationAlgorithm = "HTTPS" }
                tls.startHandshake()
                tls.outputStream.apply {
                    write("GET /api/ip HTTP/1.0\r\nHost: $HOST\r\nAccept: application/json\r\nConnection: close\r\n\r\n".toByteArray())
                    flush()
                }
                parse(tls.inputStream.buffered())
            }
        }

    internal fun parse(input: InputStream): Boolean {
        val status = readProbeLine(input, 256)
        if (!Regex("HTTP/1\\.[01] 200(?: .*|)").matches(status)) throw IOException("HTTP status")
        var contentLength: Int? = null
        for (i in 0 until 32) {
            val line = readProbeLine(input, 1024)
            if (line.isEmpty()) {
                val limit = contentLength ?: 2048
                val bytes = ByteArray(limit)
                var count = 0
                while (count < limit) {
                    val n = input.read(bytes, count, limit - count)
                    if (n < 0) break
                    count += n
                }
                if (contentLength != null && count != limit || contentLength == null && count == limit && input.read() != -1)
                    throw IOException("HTTP body size")
                val result = JSONObject(String(bytes, 0, count, Charsets.UTF_8))
                return (result.opt("IsTor") as? Boolean) ?: throw IOException("Missing IsTor flag")
            }
            val name = line.substringBefore(':')
            if (name.equals("transfer-encoding", true) || name.equals("content-encoding", true)) throw IOException("HTTP encoding")
            if (name.equals("content-length", true)) {
                if (contentLength != null) throw IOException("Repeated content length")
                contentLength = line.substringAfter(':').trim().toIntOrNull()?.takeIf { it in 1..2048 }
                    ?: throw IOException("HTTP content length")
            }
        }
        throw IOException("HTTP headers")
    }
}

internal fun readProbeLine(input: InputStream, maxBytes: Int): String {
    val value = StringBuilder()
    repeat(maxBytes) {
        val next = input.read()
        if (next == 13) {
            if (input.read() != 10) throw IOException("Invalid HTTP line ending")
            return value.toString()
        }
        if (next !in 32..126 && next != 9) throw IOException("Invalid HTTP line")
        value.append(next.toChar())
    }
    throw IOException("HTTP line too long")
}
