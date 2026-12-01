package ms.contour.scope.uce

import ms.contour.scope.network.AddressGuard
import java.io.DataInputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.security.MessageDigest
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.SynchronousQueue
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

data class GatewayConfig(
    val httpPort: Int = 10808, val socksPort: Int = 10809, val lan: Boolean = false,
    val user: String = "", val password: String = "", val maxClients: Int = 64, val timeoutMs: Int = 15_000
)

/**
 * Локальный HTTP/SOCKS5-шлюз. По умолчанию слушает только 127.0.0.1; доступ из сети — лишь по явному
 * включению и с паролем. Без внешнего сервера соединения отклоняются и напрямую не выходят.
 * Смена [upstream] не меняет локальные адрес и порты.
 */
class LocalGateway(private val config: GatewayConfig) {
    @Volatile var upstream: Upstream? = null
        set(value) {
            if (value != null && AddressGuard.isLoop(value.host, value.port, setOf(httpPort, socksPort)))
                throw IllegalArgumentException("Циклическая маршрутизация: внешний сервер указывает на сам шлюз")
            field = value
            // Старые соединения относятся к прежнему выходному адресу.
            closeSessions()
        }
    private var http: ServerSocket? = null
    private var socks: ServerSocket? = null
    private var pool: ThreadPoolExecutor? = null
    private val sockets = ConcurrentHashMap.newKeySet<Socket>()
    val clients = AtomicInteger()
    @Volatile var httpPort = config.httpPort; private set
    @Volatile var socksPort = config.socksPort; private set
    @Volatile var running = false; private set

    @Synchronized fun start() {
        if (running) return
        require(!config.lan || (config.user.length >= 3 && config.password.length >= 8)) {
            "Для доступа из локальной сети задайте логин (от 3 символов) и пароль (от 8)"
        }
        val bind = InetAddress.getByName(if (config.lan) "0.0.0.0" else "127.0.0.1")
        fun open(port: Int, name: String) = try {
            ServerSocket().apply { reuseAddress = true; bind(InetSocketAddress(bind, port), 32) }
        } catch (e: IOException) { throw IOException("Порт $port ($name) занят") }
        val first = open(config.httpPort, "HTTP")
        val second = try { open(config.socksPort, "SOCKS5") } catch (e: IOException) { first.close(); throw e }
        http = first; socks = second; httpPort = first.localPort; socksPort = second.localPort
        // На клиента нужно два потока; сверх лимита соединение закрывается сразу.
        pool = ThreadPoolExecutor(0, config.maxClients * 2 + 2, 30, TimeUnit.SECONDS, SynchronousQueue())
        running = true
        accept(first, ::serveHttp); accept(second, ::serveSocks)
    }

    private fun accept(server: ServerSocket, handler: (Socket) -> Unit) {
        Thread({
            while (!server.isClosed) {
                val client = try { server.accept() } catch (e: IOException) { break }
                val allowed = client.inetAddress.isLoopbackAddress ||
                    config.lan && (client.inetAddress.isSiteLocalAddress || client.inetAddress.isLinkLocalAddress)
                if (!allowed || clients.get() >= config.maxClients) { runCatching { client.close() }; continue }
                clients.incrementAndGet(); sockets += client
                try {
                    pool?.execute {
                        try { client.soTimeout = config.timeoutMs; handler(client) } catch (_: Exception) {
                        } finally { runCatching { client.close() }; sockets -= client; clients.decrementAndGet() }
                    } ?: client.close()
                } catch (e: java.util.concurrent.RejectedExecutionException) {
                    runCatching { client.close() }; sockets -= client; clients.decrementAndGet()
                }
            }
        }, "uce-gateway-accept").apply { isDaemon = true }.start()
    }

    private fun open(host: String, port: Int): Socket {
        val proxy = upstream ?: throw IOException("Внешний сервер не выбран")
        if (AddressGuard.isLoop(host, port, setOf(httpPort, socksPort))) throw IOException("Циклическая маршрутизация")
        return ProxyClient.tunnel(proxy, host, port, config.timeoutMs).also { sockets += it }
    }

    private fun secretEquals(a: String, b: String) = MessageDigest.isEqual(a.toByteArray(), b.toByteArray())

    private val authRequired get() = config.user.isNotEmpty()

    private fun serveHttp(client: Socket) {
        val head = ProxyClient.readHead(client.getInputStream())
        val lines = head.split("\r\n").filter { it.isNotEmpty() }
        val parts = lines.first().split(' ')
        val out = client.getOutputStream()
        fun reply(status: String, extra: String = "") { out.write("HTTP/1.1 $status\r\n${extra}Content-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()); out.flush() }
        if (parts.size < 3) return reply("400 Bad Request")
        if (authRequired) {
            val given = lines.firstOrNull { it.startsWith("Proxy-Authorization:", true) }?.substringAfter(':')?.trim().orEmpty()
            if (!secretEquals(given, "Basic " + ProxyClient.basic(config.user, config.password)))
                return reply("407 Proxy Authentication Required", "Proxy-Authenticate: Basic realm=\"ContourScope\"\r\n")
        }
        val (method, target, version) = parts
        if (method.equals("CONNECT", true)) {
            val host = target.substringBeforeLast(':').trim('[', ']')
            val port = target.substringAfterLast(':').toIntOrNull() ?: return reply("400 Bad Request")
            val remote = try { open(host, port) } catch (e: Exception) { return reply("502 Bad Gateway") }
            out.write("HTTP/1.1 200 Connection established\r\n\r\n".toByteArray()); out.flush()
            relay(client, remote)
        } else {
            val uri = runCatching { URI(target) }.getOrNull()
            if (uri?.host == null || !uri.scheme.equals("http", true)) return reply("400 Bad Request")
            val port = if (uri.port > 0) uri.port else 80
            val remote = try { open(uri.host.trim('[', ']'), port) } catch (e: Exception) { return reply("502 Bad Gateway") }
            val path = (uri.rawPath?.ifEmpty { "/" } ?: "/") + (uri.rawQuery?.let { "?$it" } ?: "")
            val headers = lines.drop(1).filterNot { it.startsWith("Proxy-", true) || it.startsWith("Connection:", true) }
            val forwarded = "$method $path $version\r\n" + headers.joinToString("") { "$it\r\n" } + "Connection: close\r\n\r\n"
            remote.getOutputStream().apply { write(forwarded.toByteArray(Charsets.ISO_8859_1)); flush() }
            relay(client, remote)
        }
    }

    private fun serveSocks(client: Socket) {
        val input = DataInputStream(client.getInputStream()); val out = client.getOutputStream()
        if (input.readUnsignedByte() != 5) return
        val methods = ByteArray(input.readUnsignedByte()).also { input.readFully(it) }
        val wanted = if (authRequired) 2 else 0
        if (methods.none { it.toInt() == wanted }) { out.write(byteArrayOf(5, 0xff.toByte())); return }
        out.write(byteArrayOf(5, wanted.toByte())); out.flush()
        if (authRequired) {
            input.readUnsignedByte()
            fun text() = String(ByteArray(input.readUnsignedByte()).also { input.readFully(it) }, Charsets.UTF_8)
            val ok = secretEquals(text(), config.user) and secretEquals(text(), config.password)
            out.write(byteArrayOf(1, if (ok) 0 else 1)); out.flush()
            if (!ok) return
        }
        fun reply(code: Int) { out.write(byteArrayOf(5, code.toByte(), 0, 1, 0, 0, 0, 0, 0, 0)); out.flush() }
        input.readUnsignedByte()
        val command = input.readUnsignedByte(); input.readUnsignedByte()
        val host = when (input.readUnsignedByte()) {
            1 -> InetAddress.getByAddress(ByteArray(4).also { input.readFully(it) }).hostAddress!!
            4 -> InetAddress.getByAddress(ByteArray(16).also { input.readFully(it) }).hostAddress!!
            3 -> String(ByteArray(input.readUnsignedByte()).also { input.readFully(it) }, Charsets.US_ASCII)
            else -> return reply(8)
        }
        val port = input.readUnsignedShort()
        if (command != 1) return reply(7) // UDP ASSOCIATE и BIND не поддерживаются
        val remote = try { open(host, port) } catch (e: Exception) { return reply(5) }
        reply(0)
        relay(client, remote)
    }

    private fun relay(client: Socket, remote: Socket) {
        client.soTimeout = 0; remote.soTimeout = 0
        fun pump(from: InputStream, to: OutputStream) {
            val buffer = ByteArray(16 * 1024)
            try { while (true) { val n = from.read(buffer); if (n < 0) break; to.write(buffer, 0, n); to.flush() } } catch (_: IOException) { }
        }
        try {
            val back = Thread({
                pump(remote.getInputStream(), client.getOutputStream())
                runCatching { client.close() }; runCatching { remote.close() }
            }, "uce-gateway-down").apply { isDaemon = true }
            back.start()
            pump(client.getInputStream(), remote.getOutputStream())
            runCatching { remote.close() }
            back.join(2_000)
        } finally { runCatching { remote.close() }; sockets -= remote }
    }

    private fun closeSessions() { sockets.toList().forEach { runCatching { it.close() } } }

    @Synchronized fun stop() {
        running = false
        runCatching { http?.close() }; runCatching { socks?.close() }
        closeSessions()
        pool?.shutdownNow(); pool = null; http = null; socks = null
    }
}
