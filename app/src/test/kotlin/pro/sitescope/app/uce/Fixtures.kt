package pro.sitescope.app.uce

import java.io.DataInputStream
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.util.concurrent.CopyOnWriteArrayList
import kotlin.concurrent.thread

/** Локальные серверы для тестов: внешняя сеть не используется. */
abstract class FixtureServer : AutoCloseable {
    private val server = ServerSocket(0, 100, InetAddress.getByName("127.0.0.1"))
    private val sockets = CopyOnWriteArrayList<Socket>()
    val port: Int get() = server.localPort

    fun listen() {
        thread(isDaemon = true) {
            while (!server.isClosed) {
                val client = try { server.accept() } catch (e: Exception) { break }
                sockets += client
                thread(isDaemon = true) { try { client.soTimeout = 5000; handle(client) } catch (_: Exception) { } finally { client.close() } }
            }
        }
    }

    protected abstract fun handle(client: Socket)
    protected fun track(socket: Socket) = socket.also { sockets += it }
    override fun close() { server.close(); sockets.forEach { runCatching { it.close() } } }
}

fun <T : FixtureServer> T.start(): T = apply { listen() }

class FakeWeb(private val respond: (path: String, headers: String) -> Pair<Int, String> = { _, _ -> 204 to "" }) : FixtureServer() {
    override fun handle(client: Socket) {
        val head = ProxyClient.readHead(client.getInputStream())
        val (code, body) = respond(head.substringAfter(' ').substringBefore(' '), head)
        val bytes = body.toByteArray()
        client.getOutputStream().apply {
            write("HTTP/1.1 $code X\r\nContent-Length: ${bytes.size}\r\nConnection: close\r\n\r\n".toByteArray()); write(bytes); flush()
        }
    }
}

/** HTTP CONNECT и обычный HTTP-прокси, SOCKS4/4a и SOCKS5 с паролем. Все цели направляются на 127.0.0.1. */
class FakeProxy(private val kind: Kind, private val user: String = "", private val password: String = "") : FixtureServer() {
    enum class Kind { HTTP, SOCKS4, SOCKS5 }
    val requested = CopyOnWriteArrayList<String>()

    override fun handle(client: Socket) {
        val input = DataInputStream(client.getInputStream()); val out = client.getOutputStream()
        when (kind) {
            Kind.HTTP -> {
                val head = ProxyClient.readHead(input)
                if (user.isNotEmpty() && !head.contains("Proxy-Authorization: Basic " + ProxyClient.basic(user, password))) {
                    out.write("HTTP/1.1 407 Auth\r\nContent-Length: 0\r\n\r\n".toByteArray()); return
                }
                val (method, target) = head.split(' ')
                if (method == "CONNECT") {
                    requested += target
                    val remote = connect(target.substringAfterLast(':').toInt())
                    out.write("HTTP/1.1 200 OK\r\n\r\n".toByteArray()); relay(client, remote)
                } else {
                    requested += target
                    val uri = URI(target)
                    val remote = connect(uri.port)
                    remote.getOutputStream().write(head.replaceFirst(target, uri.rawPath.ifEmpty { "/" }).toByteArray())
                    relay(client, remote)
                }
            }
            Kind.SOCKS5 -> {
                check(input.readUnsignedByte() == 5)
                val methods = ByteArray(input.readUnsignedByte()).also { input.readFully(it) }
                val method = if (user.isEmpty()) 0 else 2
                if (methods.none { it.toInt() == method }) { out.write(byteArrayOf(5, -1)); return }
                out.write(byteArrayOf(5, method.toByte()))
                if (method == 2) {
                    input.readUnsignedByte()
                    fun text() = String(ByteArray(input.readUnsignedByte()).also { input.readFully(it) })
                    val ok = (text() == user) and (text() == password)
                    out.write(byteArrayOf(1, if (ok) 0 else 1)); if (!ok) return
                }
                input.readFully(ByteArray(3))
                val host = when (input.readUnsignedByte()) {
                    1 -> InetAddress.getByAddress(ByteArray(4).also { input.readFully(it) }).hostAddress!!
                    4 -> InetAddress.getByAddress(ByteArray(16).also { input.readFully(it) }).hostAddress!!
                    else -> String(ByteArray(input.readUnsignedByte()).also { input.readFully(it) })
                }
                val target = input.readUnsignedShort(); requested += "$host:$target"
                val remote = connect(target)
                out.write(byteArrayOf(5, 0, 0, 1, 0, 0, 0, 0, 0, 0)); relay(client, remote)
            }
            Kind.SOCKS4 -> {
                check(input.readUnsignedByte() == 4); input.readUnsignedByte()
                val target = input.readUnsignedShort()
                val ip = ByteArray(4).also { input.readFully(it) }
                fun cString(): String { val b = StringBuilder(); while (true) { val c = input.read(); if (c <= 0) break; b.append(c.toChar()) }; return b.toString() }
                cString()
                val host = if (ip[0].toInt() == 0 && ip[1].toInt() == 0 && ip[2].toInt() == 0 && ip[3].toInt() != 0) cString() else InetAddress.getByAddress(ip).hostAddress!!
                requested += "$host:$target"
                val remote = connect(target)
                out.write(byteArrayOf(0, 0x5a, 0, 0, 0, 0, 0, 0)); relay(client, remote)
            }
        }
    }

    private fun connect(port: Int) = track(Socket().apply { connect(InetSocketAddress("127.0.0.1", port), 3000) })

    private fun relay(a: Socket, b: Socket) {
        fun pump(from: InputStream, to: OutputStream) = runCatching { from.copyTo(object : OutputStream() {
            override fun write(v: Int) { to.write(v); to.flush() }
            override fun write(v: ByteArray, off: Int, len: Int) { to.write(v, off, len); to.flush() }
        }) }
        val back = thread(isDaemon = true) { pump(b.getInputStream(), a.getOutputStream()); runCatching { a.close() } }
        pump(a.getInputStream(), b.getOutputStream()); back.join(1000); b.close()
    }
}

fun server(id: Long, protocol: Protocol = Protocol.HTTP, status: ServerStatus = ServerStatus.VERIFIED, score: Int = 50, country: String = "DE") =
    ServerRecord(id = id, fingerprint = "f$id", protocol = protocol, host = "198.51.0.$id", port = 8080,
        link = "${protocol.wire}://198.51.0.$id:8080", status = status, score = score, country = country, https = true, latencyMs = 100)
