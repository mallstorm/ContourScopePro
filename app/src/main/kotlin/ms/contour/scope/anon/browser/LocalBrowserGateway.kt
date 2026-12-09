package ms.contour.scope.anon.browser

import ms.contour.scope.anon.AnonProxy
import ms.contour.scope.network.Socks5
import java.io.BufferedInputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.Semaphore

internal enum class LocalBrowserMode(val id: String) {
    WEB("web"), TOR("tor"), I2P("i2p");

    fun allows(host: String): Boolean {
        val normalized = canonicalHost(host) ?: return false
        return when (this) {
            WEB -> !normalized.endsWith(".onion") && !normalized.endsWith(".i2p")
            TOR -> !normalized.endsWith(".i2p")
            I2P -> normalized.endsWith(".i2p")
        }
    }

    companion object {
        private val label = Regex("[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?")
        private val privateSuffixes = setOf("local", "lan", "localhost", "internal", "test", "invalid", "home")
        fun canonicalHost(host: String): String? {
            val value = host.trimEnd('.').lowercase(Locale.ROOT)
            if (value.length > 253 || value.endsWith(".home.arpa")) return null
            val parts = value.split('.')
            if (parts.size < 2 || (parts.last().firstOrNull() ?: '0') !in 'a'..'z' || parts.last() in privateSuffixes) return null
            return value.takeIf { parts.all(label::matches) }
        }

        /** Exclude host-local, LAN, transition and reserved ranges before opening a direct socket. */
        fun publicAddress(address: InetAddress): Boolean {
            if (address.isAnyLocalAddress || address.isLoopbackAddress || address.isLinkLocalAddress ||
                address.isSiteLocalAddress || address.isMulticastAddress) return false
            val bytes = address.address
            val a = bytes[0].toInt() and 255
            val b = bytes[1].toInt() and 255
            val c = bytes[2].toInt() and 255
            if (bytes.size == 4) return a in 1..223 && a !in setOf(10, 127) &&
                !(a == 100 && b in 64..127) && !(a == 169 && b == 254) &&
                !(a == 172 && b in 16..31) && !(a == 192 && b == 168) &&
                !(a == 192 && b == 0) && !(a == 192 && b == 88 && c == 99) &&
                !(a == 198 && (b == 18 || b == 19 || (b == 51 && c == 100))) &&
                !(a == 203 && b == 0 && c == 113)
            // Public IPv6 unicast only; reject 6to4 and 2001::/23 special-purpose assignments.
            return bytes.size == 16 && a in 0x20..0x3f && !(a == 0x20 && b == 0x02) &&
                !(a == 0x20 && b == 0x01 && (c <= 1 || (c == 0x0d && (bytes[3].toInt() and 255) == 0xb8)))
        }
    }
}

internal data class BrowserProxyRequest(
    val method: String,
    val host: String,
    val port: Int,
    val path: String,
    val body: Int,
    val headers: List<Pair<String, String>>,
) {
    val connect: Boolean get() = method == "CONNECT"
    val authority: String get() = if (port == 80) host else "$host:$port"

    fun header(absolute: Boolean): ByteArray = buildString {
        val target = when {
            connect -> authority
            absolute -> "http://$authority$path"
            else -> path
        }
        append("$method $target HTTP/1.1\r\nHost: $authority\r\n")
        if (!connect) {
            for ((key, value) in headers) append("$key: $value\r\n")
            append("Connection: close\r\n")
        }
        append("\r\n")
    }.toByteArray(Charsets.ISO_8859_1)

    companion object {
        private val token = Regex("[!#$%&'*+.^_`|~0-9A-Za-z-]+")
        private val dropped = setOf("host", "connection", "proxy-connection", "proxy-authenticate", "proxy-authorization", "keep-alive", "te", "trailer")
        private val methods = setOf("CONNECT", "GET", "HEAD", "POST", "PUT", "DELETE", "OPTIONS", "PATCH")
        fun parse(bytes: ByteArray): BrowserProxyRequest? {
            val lines = String(bytes, Charsets.ISO_8859_1).removeSuffix("\r\n\r\n").split("\r\n")
            val start = lines.first().split(' ')
            if (start.size != 3 || start[0] !in methods || start[2] !in setOf("HTTP/1.0", "HTTP/1.1")) return null
            val method = start[0]
            val target = start[1]
            if (target.any { it.code <= 32 || it.code >= 127 }) return null
            val tls = method == "CONNECT"
            val uri = runCatching { URI(if (tls) "https://$target" else target) }.getOrNull() ?: return null
            if (uri.rawUserInfo != null || uri.rawFragment != null || (tls && (!uri.rawPath.isNullOrEmpty() || uri.rawQuery != null)) ||
                !uri.scheme.equals(if (tls) "https" else "http", ignoreCase = true)) return null
            val actualHost = uri.host ?: return null
            val host = LocalBrowserMode.canonicalHost(actualHost) ?: return null
            val port = if (tls) 443 else 80
            if (tls && uri.port != port || !tls && uri.port != -1 && uri.port != port) return null
            val headers = mutableListOf<Pair<String, String>>()
            val connectionNames = mutableSetOf<String>()
            var body: Int? = null
            var hasHost = false
            for (line in lines.drop(1)) {
                val key = line.substringBefore(':')
                if (line.indexOf(':') <= 0 || !token.matches(key)) return null
                val value = line.substringAfter(':').trim(' ', '\t')
                if (value.any { it.code < 32 && it != '\t' || it.code == 127 }) return null
                val name = key.lowercase(Locale.ROOT)
                when (name) {
                    "host" -> {
                        if (hasHost) return null
                        hasHost = true
                        val sameHost = LocalBrowserMode.canonicalHost(value.substringBefore(':')) == host
                        if (!sameHost || (':' in value && value.substringAfter(':') != port.toString())) return null
                    }
                    "transfer-encoding", "upgrade", "expect" -> return null
                    "content-length" -> {
                        if (body != null) return null
                        body = value.toIntOrNull()?.takeIf { it in 0..(16 * 1024 * 1024) } ?: return null
                    }
                    "connection", "proxy-connection" -> connectionNames += value.split(',').map { it.trim().lowercase(Locale.ROOT) }
                }
                if (name !in dropped) headers += key to value
            }
            if (tls && body != null && body != 0 || "content-length" in connectionNames) return null
            val path = uri.rawPath.orEmpty().ifEmpty { "/" } + (uri.rawQuery?.let { "?$it" } ?: "")
            return BrowserProxyRequest(method, host, port, path, body ?: 0,
                headers.filterNot { it.first.lowercase(Locale.ROOT) in connectionNames })
        }
    }
}

/**
 * A fixed-route loopback gateway. Browser requests never select another mode.
 * One HTTP request per connection; CONNECT is only to the same validated authority.
 */
internal class LocalBrowserGateway(
    private val mode: LocalBrowserMode,
    private val upstreamPort: () -> Int,
    private val connectMs: Int = 12_000,
) : AutoCloseable {
    private val loopback = InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))
    private val workers = Executors.newCachedThreadPool { r -> Thread(r, "browser-route-${mode.id}").apply { isDaemon = true } }
    private val slots = Semaphore(16)
    private val live = ConcurrentHashMap.newKeySet<Socket>()
    private val server = ServerSocket(0, 24, loopback)
    val port: Int get() = server.localPort

    init {
        workers.execute {
            while (!server.isClosed) {
                val socket = try { server.accept() } catch (_: IOException) { break }
                if (!slots.tryAcquire()) { socket.closeQuietly(); continue }
                try {
                    workers.execute {
                        try { handle(socket) } finally { slots.release() }
                    }
                } catch (_: RejectedExecutionException) {
                    slots.release()
                    socket.closeQuietly()
                }
            }
        }
    }

    private fun handle(client: Socket) {
        live += client
        try {
            if (server.isClosed) return
            client.soTimeout = 12_000
            val input = BufferedInputStream(client.getInputStream())
            val output = client.getOutputStream()
            val request = AnonProxy.readHead(input)?.let(BrowserProxyRequest::parse)
                ?: return reply(output, 400)
            if (!mode.allows(request.host)) return reply(output, 403)
            val upstream = try { connect(request) } catch (_: IOException) { return reply(output, 502) }
            live += upstream
            try {
                if (server.isClosed) return
                client.soTimeout = 120_000
                upstream.soTimeout = 120_000
                val dest = upstream.getOutputStream()
                if (request.connect) {
                    output.write("HTTP/1.1 200 Connection Established\r\n\r\n".toByteArray())
                    output.flush()
                    val upload = workers.submit {
                        try { input.copyTo(dest); dest.flush() }
                        catch (_: IOException) { } finally { runCatching { upstream.shutdownOutput() } }
                    }
                    try { upstream.getInputStream().copyTo(output); output.flush() }
                    finally { upload.cancel(true) }
                } else {
                    dest.write(request.header(absolute = mode == LocalBrowserMode.I2P))
                    copyExactly(input, dest, request.body)
                    dest.flush()
                    upstream.getInputStream().copyTo(output)
                    output.flush()
                }
            } finally { live -= upstream; upstream.closeQuietly() }
        } catch (_: IOException) { }
        finally { live -= client; client.closeQuietly() }
    }

    private fun connect(request: BrowserProxyRequest): Socket = when (mode) {
        LocalBrowserMode.TOR -> Socks5.connect("127.0.0.1", enginePort(), request.host, request.port, connectMs)
        LocalBrowserMode.I2P -> dial(InetSocketAddress(loopback, enginePort())).apply {
            if (request.connect) {
                try {
                    val out = getOutputStream()
                    out.write(request.header(absolute = true))
                    out.flush()
                    // Do not buffer and discard initial bytes from the tunnel.
                    val head = AnonProxy.readHead(getInputStream()) ?: throw IOException("I2P не ответил")
                    if (!String(head, Charsets.ISO_8859_1).startsWith("HTTP/1.1 200 ") &&
                        !String(head, Charsets.ISO_8859_1).startsWith("HTTP/1.0 200 ")) throw IOException("I2P отклонил туннель")
                } catch (e: IOException) { closeQuietly(); throw e }
            }
        }
        LocalBrowserMode.WEB -> {
            // Validate and connect to the same resolved address; no DNS rebinding between steps.
            val address = InetAddress.getAllByName(request.host).firstOrNull(LocalBrowserMode::publicAddress)
                ?: throw IOException("Локальные адреса запрещены")
            dial(InetSocketAddress(address, request.port))
        }
    }

    private fun enginePort() = upstreamPort().takeIf { it in 1..65535 }
        ?: throw IOException("Сетевой движок не готов")

    private fun dial(address: InetSocketAddress): Socket = Socket().apply {
        try {
            connect(address, connectMs)
            soTimeout = connectMs
        } catch (e: IOException) { closeQuietly(); throw e }
    }

    override fun close() {
        runCatching { server.close() }
        live.forEach(Socket::closeQuietly)
        workers.shutdownNow()
    }

    private fun reply(output: OutputStream, status: Int) {
        val reason = when (status) { 400 -> "Bad Request"; 403 -> "Forbidden"; else -> "Bad Gateway" }
        val message = when (status) {
            403 -> "Этот адрес недоступен в выбранном режиме."
            502 -> "Сетевой маршрут не ответил. Прямое подключение не используется."
            else -> "Неподдерживаемый запрос браузера."
        }
        val body = message.toByteArray()
        output.write("HTTP/1.1 $status $reason\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: ${body.size}\r\nConnection: close\r\n\r\n".toByteArray())
        output.write(body)
        output.flush()
    }

    private fun copyExactly(input: InputStream, output: OutputStream, count: Int) {
        val buf = ByteArray(8192)
        var left = count
        while (left > 0) {
            val n = input.read(buf, 0, minOf(left, buf.size))
            if (n < 0) throw IOException("Неполное тело запроса")
            left -= n
            output.write(buf, 0, n)
        }
    }
}

private fun Socket.closeQuietly() { runCatching { close() } }
