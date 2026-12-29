package ms.contour.scope.dpi

import ms.contour.scope.network.Socks5
import java.net.Socket
import java.net.SocketTimeoutException
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

enum class ProbeStage { CONNECT, TLS, RESPONSE, BODY, HTTP_STATUS, OK }

/** Valid TLS and an HTTP response are distinct from confirmed usable content. */
object DpiProbe {
    class Result(val host: String, val ok: Boolean, val ms: Long, val bytes: Int, val reason: String,
                 val stage: ProbeStage = if (ok) ProbeStage.OK else ProbeStage.CONNECT, val status: Int? = null) {
        // A server-side denial or rate limit is not evidence that the DPI blocked the connection.
        val httpReachable: Boolean get() = status != null && status in 200..599
        val transportFailed: Boolean get() = !ok && !httpReachable
    }

    internal fun assessHttp(status: Int, received: Long, declared: Long, limit: Int, timedOut: Boolean): Pair<ProbeStage, String> {
        if (status !in 200..599) return ProbeStage.RESPONSE to "Нет итогового HTTP-ответа"
        if (status !in 200..399) return ProbeStage.HTTP_STATUS to "HTTP $status — сервер ответил, доступ не подтверждён"
        val expected = if (declared >= 0) minOf(declared, limit.toLong()) else -1L
        if (expected >= 0 && received < expected) return ProbeStage.BODY to "Обрыв тела: $received из $expected Б"
        if (timedOut && received < limit && (expected < 0 || received < expected)) return ProbeStage.BODY to "Тайм-аут чтения ($received Б)"
        if (status in 200..299 && status != 204 && status != 205 && limit > 0 && received == 0L)
            return ProbeStage.HTTP_STATUS to "HTTP $status — пустое тело, содержимое не подтверждено"
        return ProbeStage.OK to "HTTP $status"
    }

    fun https(host: String, socksPort: Int, timeoutMs: Int, readLimit: Int = 64 * 1024, ip: String? = null): Result {
        val t0 = android.os.SystemClock.elapsedRealtime()
        var raw: Socket? = null
        var tls: SSLSocket? = null
        var stage = ProbeStage.CONNECT
        try {
            val plain = Socks5.connect("127.0.0.1", socksPort, ip ?: host, 443, timeoutMs)
            raw = plain
            plain.soTimeout = timeoutMs
            stage = ProbeStage.TLS
            val ssl = ((SSLSocketFactory.getDefault() as SSLSocketFactory).createSocket(plain, host, 443, true) as SSLSocket)
            tls = ssl
            ssl.soTimeout = timeoutMs
            ssl.startHandshake()
            if (!HttpsURLConnection.getDefaultHostnameVerifier().verify(host, ssl.session)) return fail(host, t0, stage, "сертификат не для этого имени")
            stage = ProbeStage.RESPONSE
            ssl.outputStream.apply {
                write(("GET / HTTP/1.1\r\nHost: $host\r\nUser-Agent: Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 Chrome/124.0 Mobile Safari/537.36\r\nAccept: */*\r\nConnection: close\r\n\r\n").toByteArray())
                flush()
            }
            val input = ssl.inputStream
            val head = StringBuilder()
            var total = 0
            val buf = ByteArray(8192)
            var headDone = false
            var timeout = false
            var status = 0
            var declared = -1L
            val deadline = android.os.SystemClock.elapsedRealtime() + timeoutMs.toLong() * 2
            while (total < readLimit) {
                val remaining = deadline - android.os.SystemClock.elapsedRealtime()
                if (remaining <= 0L) { timeout = true; break }
                ssl.soTimeout = minOf(timeoutMs.toLong(), remaining).coerceAtLeast(1L).toInt()
                val n = try { input.read(buf) } catch (_: SocketTimeoutException) { timeout = true; -1 }
                if (n < 0) break
                if (!headDone) {
                    head.append(String(buf, 0, n, Charsets.ISO_8859_1))
                    val i = head.indexOf("\r\n\r\n")
                    if (i < 0) {
                        if (head.length > 16384) return fail(host, t0, stage, "Слишком большой HTTP-заголовок")
                        continue
                    }
                    val headers = head.substring(0, i)
                    status = headers.lineSequence().firstOrNull()?.split(' ')?.getOrNull(1)?.toIntOrNull() ?: 0
                    declared = Regex("(?i)(?:^|\\r\\n)content-length:\\s*(\\d+)").find(headers)?.groupValues?.get(1)?.toLongOrNull() ?: -1L
                    headDone = true
                    total = head.length - i - 4
                    stage = ProbeStage.BODY
                    if (status !in 200..399) break
                    if (status == 204 || status == 304) { declared = 0; break }
                } else total += n
                if (declared >= 0 && total.toLong() >= minOf(declared, readLimit.toLong())) break
            }
            if (!headDone) return fail(host, t0, ProbeStage.RESPONSE, if (timeout) "Тайм-аут HTTP-ответа" else "Неполный HTTP-ответ")
            val assessment = assessHttp(status, total.toLong(), declared, readLimit, timeout)
            // Transport/body failures remain candidates; an explicit server denial is not scored as opened.
            val explicitStatus = if (assessment.first == ProbeStage.BODY || assessment.first == ProbeStage.RESPONSE) null else status
            return Result(host, assessment.first == ProbeStage.OK, android.os.SystemClock.elapsedRealtime() - t0, total,
                assessment.second, assessment.first, explicitStatus)
        } catch (e: Exception) {
            val why = if (e is SocketTimeoutException) "тайм-аут" else (e.message ?: e.javaClass.simpleName).take(100)
            return fail(host, t0, stage, why)
        } finally {
            try { tls?.close() } catch (_: Exception) { }
            try { raw?.close() } catch (_: Exception) { }
        }
    }

    fun http(host: String, socksPort: Int, timeoutMs: Int): Result {
        val t0 = android.os.SystemClock.elapsedRealtime()
        var s: Socket? = null
        var stage = ProbeStage.CONNECT
        return try {
            s = Socks5.connect("127.0.0.1", socksPort, host, 80, timeoutMs)
            s.soTimeout = timeoutMs
            stage = ProbeStage.RESPONSE
            s.getOutputStream().apply { write("GET / HTTP/1.1\r\nHost: $host\r\nUser-Agent: Mozilla/5.0\r\nConnection: close\r\n\r\n".toByteArray()); flush() }
            val line = s.getInputStream().bufferedReader(Charsets.ISO_8859_1).readLine() ?: return fail(host, t0, stage, "нет ответа")
            val status = line.split(' ').getOrNull(1)?.toIntOrNull() ?: return fail(host, t0, stage, "не HTTP-ответ")
            val a = assessHttp(status, 0, -1, 0, false)
            Result(host, a.first == ProbeStage.OK, android.os.SystemClock.elapsedRealtime() - t0, 0, a.second, a.first, status)
        } catch (e: Exception) {
            fail(host, t0, stage, (e.message ?: e.javaClass.simpleName).take(80))
        } finally { try { s?.close() } catch (_: Exception) { } }
    }

    private fun fail(host: String, t0: Long, stage: ProbeStage, why: String): Result {
        val prefix = when (stage) {
            ProbeStage.CONNECT -> "SOCKS/соединение"
            ProbeStage.TLS -> "TLS"
            ProbeStage.RESPONSE -> "HTTP"
            ProbeStage.BODY -> "Чтение"
            else -> "Проверка"
        }
        return Result(host, false, android.os.SystemClock.elapsedRealtime() - t0, 0, "$prefix: $why", stage)
    }
}
