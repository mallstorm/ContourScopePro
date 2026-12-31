package ms.contour.scope.uce

import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.IOException
import java.io.InputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URI
import java.net.URLDecoder
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

/** Внешний прокси-сервер, через который открывается туннель. [address] — уже проверенный IP. */
data class Upstream(
    val protocol: Protocol,
    val host: String,
    val port: Int,
    val user: String = "",
    val password: String = "",
    val address: InetAddress? = null
) {
    override fun toString() = "${protocol.wire}://$host:$port"

    companion object {
        fun fromLink(link: String, address: InetAddress? = null): Upstream {
            val parsed = LinkParser.parseProxy(link) ?: throw IllegalArgumentException("Некорректная ссылка прокси")
            return Upstream(parsed.protocol, parsed.host, parsed.port, parsed.user, parsed.password, address)
        }
    }
}

class ProxyAuthException(message: String) : IOException(message)
class ProxyProtocolException(message: String) : IOException(message)

/**
 * Рукопожатия HTTP CONNECT, HTTPS-прокси, SOCKS4/4a/5. TLS-сертификаты проверяются всегда:
 * и самого HTTPS-прокси, и конечного ресурса.
 */
class ProxyDialer(val resolve: (String) -> Array<InetAddress>, val socket: () -> Socket) {
    fun connect(host: String, port: Int, timeoutMs: Int): Socket = socket().also { raw ->
        try { raw.connect(InetSocketAddress(resolve(host).first(), port), timeoutMs); raw.soTimeout = timeoutMs }
        catch (e: Exception) { raw.close(); throw e }
    }
}

object ProxyClient {
    fun tunnel(
        proxy: Upstream, targetHost: String, targetPort: Int, timeoutMs: Int,
        tlsFactory: SSLSocketFactory = SSLSocketFactory.getDefault() as SSLSocketFactory,
        dialer: ProxyDialer? = null,
        onSocket: (Socket) -> Unit = {}
    ): Socket {
        require(targetPort in 1..65535)
        require(targetHost.isNotEmpty() && targetHost.none { it <= ' ' }) { "Некорректный адрес назначения" }
        var socket = dialer?.socket?.invoke() ?: Socket()
        onSocket(socket)
        try {
            val address = proxy.address ?: (dialer?.resolve?.invoke(proxy.host)?.first() ?: InetAddress.getByName(proxy.host))
            socket.connect(InetSocketAddress(address, proxy.port), timeoutMs)
            socket.soTimeout = timeoutMs
            when (proxy.protocol) {
                Protocol.HTTP -> connectHttp(socket, proxy, targetHost, targetPort)
                Protocol.HTTPS -> {
                    socket = tls(socket, proxy.host, proxy.port, tlsFactory)
                    connectHttp(socket, proxy, targetHost, targetPort)
                }
                Protocol.SOCKS5 -> socks5(socket, proxy, targetHost, targetPort)
                Protocol.SOCKS4 -> socks4(socket, proxy, targetHost, targetPort, remoteDns = false, resolver = dialer?.resolve ?: InetAddress::getAllByName)
                Protocol.SOCKS4A -> socks4(socket, proxy, targetHost, targetPort, remoteDns = true, resolver = dialer?.resolve ?: InetAddress::getAllByName)
                else -> throw ProxyProtocolException("Протокол ${proxy.protocol.title} обслуживается транспортным движком")
            }
            return socket
        } catch (e: Throwable) {
            runCatching { socket.close() }
            throw e
        }
    }

    /** TLS с проверкой цепочки и имени узла. */
    fun tls(plain: Socket, host: String, port: Int, factory: SSLSocketFactory = SSLSocketFactory.getDefault() as SSLSocketFactory): SSLSocket {
        val name = host.trim('[', ']')
        val ssl = factory.createSocket(plain, name, port, true) as SSLSocket
        val parameters = ssl.sslParameters
        parameters.endpointIdentificationAlgorithm = "HTTPS"
        if (!isIpLiteral(name)) parameters.serverNames = listOf(SNIHostName(name))
        ssl.sslParameters = parameters
        ssl.startHandshake()
        return ssl
    }

    private val IPV4_LITERAL = Regex("^\\d{1,3}(\\.\\d{1,3}){3}$")
    fun isIpLiteral(host: String) = host.contains(':') || IPV4_LITERAL.matches(host)

    private fun hostHeader(host: String, port: Int) = (if (host.contains(':')) "[$host]" else host) + ":" + port

    private fun connectHttp(socket: Socket, proxy: Upstream, host: String, port: Int) {
        val target = hostHeader(host, port)
        val request = StringBuilder("CONNECT $target HTTP/1.1\r\nHost: $target\r\n")
        if (proxy.user.isNotEmpty()) request.append("Proxy-Authorization: Basic ").append(basic(proxy.user, proxy.password)).append("\r\n")
        request.append("\r\n")
        socket.getOutputStream().apply { write(request.toString().toByteArray(Charsets.ISO_8859_1)); flush() }
        val head = readHead(socket.getInputStream())
        val code = head.lineSequence().first().split(' ').getOrNull(1)?.toIntOrNull()
            ?: throw ProxyProtocolException("Ответ не похож на HTTP-прокси")
        if (code == 407) throw ProxyAuthException("Прокси требует авторизацию (407)")
        if (code !in 200..299) throw ProxyProtocolException("CONNECT отклонён: HTTP $code")
    }

    fun basic(user: String, password: String): String = base64("$user:$password".toByteArray(Charsets.UTF_8))

    fun base64(data: ByteArray): String = java.util.Base64.getEncoder().encodeToString(data)

    /** Читает заголовки по байту, чтобы не захватить данные туннеля. */
    fun readHead(input: InputStream, limit: Int = 16 * 1024): String {
        val out = ByteArrayOutputStream()
        var state = 0
        while (out.size() < limit) {
            val b = input.read()
            if (b < 0) throw ProxyProtocolException("Соединение закрыто до конца заголовков")
            out.write(b)
            state = when {
                b == '\r'.code && (state == 0 || state == 2) -> state + 1
                b == '\n'.code && (state == 1 || state == 3) -> state + 1
                b == '\r'.code -> 1
                else -> 0
            }
            if (state == 4) return out.toString("ISO-8859-1")
        }
        throw ProxyProtocolException("Слишком большие заголовки")
    }

    private fun socks5(socket: Socket, proxy: Upstream, host: String, port: Int) {
        val out = socket.getOutputStream()
        val input = DataInputStream(socket.getInputStream())
        val auth = proxy.user.isNotEmpty()
        out.write(if (auth) byteArrayOf(5, 2, 0, 2) else byteArrayOf(5, 1, 0)); out.flush()
        if (input.readUnsignedByte() != 5) throw ProxyProtocolException("Это не SOCKS5")
        when (input.readUnsignedByte()) {
            0 -> Unit
            2 -> {
                if (!auth) throw ProxyAuthException("SOCKS5 требует авторизацию")
                val u = proxy.user.toByteArray(Charsets.UTF_8); val p = proxy.password.toByteArray(Charsets.UTF_8)
                require(u.size <= 255 && p.size <= 255)
                out.write(byteArrayOf(1, u.size.toByte()) + u + byteArrayOf(p.size.toByte()) + p); out.flush()
                input.readUnsignedByte()
                if (input.readUnsignedByte() != 0) throw ProxyAuthException("SOCKS5: логин или пароль отклонены")
            }
            else -> throw ProxyAuthException("SOCKS5: нет подходящего способа авторизации")
        }
        val addressBytes = if (isIpLiteral(host)) InetAddress.getByName(host).address else null
        val destination = when {
            addressBytes != null -> byteArrayOf(if (addressBytes.size == 4) 1 else 4) + addressBytes
            else -> {
                val name = host.toByteArray(Charsets.US_ASCII)
                require(name.size <= 255)
                byteArrayOf(3, name.size.toByte()) + name
            }
        }
        out.write(byteArrayOf(5, 1, 0) + destination + byteArrayOf((port shr 8).toByte(), port.toByte())); out.flush()
        if (input.readUnsignedByte() != 5) throw ProxyProtocolException("Некорректный ответ SOCKS5")
        val reply = input.readUnsignedByte()
        if (reply != 0) throw ProxyProtocolException("SOCKS5 отклонил соединение (код $reply)")
        input.readUnsignedByte()
        val skip = when (input.readUnsignedByte()) { 1 -> 4; 4 -> 16; 3 -> input.readUnsignedByte(); else -> throw ProxyProtocolException("Неизвестный тип адреса") }
        input.readFully(ByteArray(skip + 2))
    }

    private fun socks4(socket: Socket, proxy: Upstream, host: String, port: Int, remoteDns: Boolean,
        resolver: (String) -> Array<InetAddress>) {
        val out = socket.getOutputStream()
        val name: ByteArray?
        val ip: ByteArray
        if (remoteDns && !isIpLiteral(host)) {
            ip = byteArrayOf(0, 0, 0, 1); name = host.toByteArray(Charsets.US_ASCII)
        } else {
            ip = resolver(host).firstOrNull { it.address.size == 4 }?.address
                ?: throw ProxyProtocolException("SOCKS4 поддерживает только IPv4")
            name = null
        }
        var request = byteArrayOf(4, 1, (port shr 8).toByte(), port.toByte()) + ip + proxy.user.toByteArray(Charsets.UTF_8) + byteArrayOf(0)
        if (name != null) request += name + byteArrayOf(0)
        out.write(request); out.flush()
        val reply = ByteArray(8)
        DataInputStream(socket.getInputStream()).readFully(reply)
        if (reply[0].toInt() != 0) throw ProxyProtocolException("Это не SOCKS4")
        if (reply[1].toInt() != 0x5a) throw ProxyProtocolException("SOCKS4 отклонил соединение (код ${reply[1].toInt() and 0xff})")
    }

    data class Response(val code: Int, val body: String, val bytes: Int, val headers: Map<String, String>)

    /** Один HTTP-запрос по уже открытому соединению с ограничением объёма и общего времени. */
    fun request(socket: Socket, host: String, path: String, maxBytes: Int = 64 * 1024, deadlineMs: Long = 15_000, absolute: String? = null, extra: String = ""): Response {
        val head = "GET ${absolute ?: path} HTTP/1.1\r\nHost: $host\r\nUser-Agent: Mozilla/5.0 ContourScope-UCE/1\r\n" +
            "Accept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n$extra\r\n"
        socket.getOutputStream().apply { write(head.toByteArray(Charsets.ISO_8859_1)); flush() }
        val input = socket.getInputStream()
        val lines = readHead(input).split("\r\n").filter { it.isNotEmpty() }
        val code = lines.first().split(' ').getOrNull(1)?.toIntOrNull() ?: throw ProxyProtocolException("Некорректный HTTP-ответ")
        val headers = lines.drop(1).filter { ':' in it }.associate { it.substringBefore(':').trim().lowercase() to it.substringAfter(':').trim() }
        val length = headers["content-length"]?.toIntOrNull()
        val chunked = headers["transfer-encoding"]?.contains("chunked", true) == true
        val body = ByteArrayOutputStream()
        if (code != 204 && code != 304 && length != 0) {
            val deadline = System.currentTimeMillis() + deadlineMs
            val buffer = ByteArray(4096)
            while (body.size() < maxBytes && System.currentTimeMillis() < deadline) {
                val n = input.read(buffer); if (n < 0) break
                body.write(buffer, 0, n)
                if (!chunked && length != null && body.size() >= length) break
                if (chunked && String(buffer, 0, n, Charsets.ISO_8859_1).endsWith("0\r\n\r\n")) break
            }
        }
        val raw = body.toByteArray()
        val decoded = if (chunked) dechunk(raw) else raw
        return Response(code, String(decoded, Charsets.UTF_8), decoded.size, headers)
    }

    private fun dechunk(data: ByteArray): ByteArray {
        val out = ByteArrayOutputStream(); var i = 0
        while (i < data.size) {
            var end = i
            while (end + 1 < data.size && !(data[end] == '\r'.code.toByte() && data[end + 1] == '\n'.code.toByte())) end++
            val size = String(data, i, end - i, Charsets.ISO_8859_1).substringBefore(';').trim().toIntOrNull(16) ?: break
            if (size == 0) break
            val start = end + 2
            if (start >= data.size) break
            out.write(data, start, minOf(size, data.size - start))
            i = start + size + 2
        }
        return out.toByteArray()
    }

    /** GET по URL через прокси. Для https проверяется сертификат целевого ресурса. */
    fun fetch(proxy: Upstream?, url: String, timeoutMs: Int, maxBytes: Int = 64 * 1024,
              tlsFactory: SSLSocketFactory = SSLSocketFactory.getDefault() as SSLSocketFactory,
              dialer: ProxyDialer? = null,
              direct: (String, Int) -> Socket = { h, p -> Socket().apply { connect(InetSocketAddress(h, p), timeoutMs); soTimeout = timeoutMs } }): Response {
        val uri = URI(url)
        val secure = uri.scheme.equals("https", true)
        val host = uri.host?.trim('[', ']') ?: throw IllegalArgumentException("Некорректный адрес теста")
        val port = if (uri.port > 0) uri.port else if (secure) 443 else 80
        val path = (uri.rawPath?.ifEmpty { "/" } ?: "/") + (uri.rawQuery?.let { "?$it" } ?: "")
        val header = if (uri.port > 0) hostHeader(host, port) else if (host.contains(':')) "[$host]" else host
        // Обычный HTTP через HTTP(S)-прокси идёт запросом с абсолютным URL, без CONNECT.
        if (!secure && proxy != null && (proxy.protocol == Protocol.HTTP || proxy.protocol == Protocol.HTTPS)) {
            var socket = dialer?.socket?.invoke() ?: Socket()
            try {
                socket.connect(InetSocketAddress(proxy.address ?: (dialer?.resolve?.invoke(proxy.host)?.first() ?: InetAddress.getByName(proxy.host)), proxy.port), timeoutMs)
                socket.soTimeout = timeoutMs
                if (proxy.protocol == Protocol.HTTPS) socket = tls(socket, proxy.host, proxy.port, tlsFactory)
                val auth = if (proxy.user.isEmpty()) "" else "Proxy-Authorization: Basic ${basic(proxy.user, proxy.password)}\r\n"
                val response = request(socket, header, path, maxBytes, timeoutMs * 2L, absolute = url, extra = auth)
                if (response.code == 407) throw ProxyAuthException("Прокси требует авторизацию (407)")
                return response
            } finally { runCatching { socket.close() } }
        }
        var socket = if (proxy == null) dialer?.connect(host, port, timeoutMs) ?: direct(host, port) else tunnel(proxy, host, port, timeoutMs, tlsFactory, dialer)
        try {
            if (secure) socket = tls(socket, host, port, tlsFactory)
            return request(socket, header, path, maxBytes, timeoutMs * 2L)
        } finally { runCatching { socket.close() } }
    }

    fun decode(value: String): String = runCatching { URLDecoder.decode(value.replace("+", "%2B"), "UTF-8") }.getOrDefault(value)
}
