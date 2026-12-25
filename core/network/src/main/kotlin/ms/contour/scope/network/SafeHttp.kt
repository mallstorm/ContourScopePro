package ms.contour.scope.network

import android.net.Network
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.Proxy
import java.net.URL

/**
 * Общая загрузка по HTTP(S): тайм-ауты, ограничение объёма, времени и числа перенаправлений, отмена,
 * стандартная проверка TLS и политика адресов на каждом переходе.
 *
 * [Request.userProvided] — адрес задан самим пользователем: тогда он может вести в локальную сеть.
 * Адреса из публичных источников не могут. Проверяется результат DNS перед подключением; HttpURLConnection
 * разрешает имя повторно, поэтому подмена ответа DNS между проверкой и подключением этим не исключается.
 */
class SafeHttp(
    private val resolver: (String) -> Array<InetAddress> = InetAddress::getAllByName,
    private val open: (URL) -> HttpURLConnection = { it.openConnection() as HttpURLConnection }
) {
    data class Request(
        val url: String,
        val userProvided: Boolean,
        /** Разрешать ли пользовательскому адресу перенаправить в локальную сеть. */
        val privateRedirects: Boolean = false,
        val requireHttps: Boolean = false,
        val maxBytes: Int = 2 * 1024 * 1024,
        /** true — вернуть первые [maxBytes], false — считать превышение ошибкой. */
        val truncate: Boolean = false,
        val maxRedirects: Int = 4,
        val connectTimeoutMs: Int = 8_000,
        val readTimeoutMs: Int = 12_000,
        val deadlineMs: Long = 45_000,
        val headers: Map<String, String> = emptyMap(),
        // Conditional validators belong to the initial URL only, never a redirect.
        val ifNoneMatch: String = "",
        val ifModifiedSince: String = "",
        val acceptType: (String) -> Boolean = { true }
    )

    enum class Failure { NONE, BAD_URL, BLOCKED, TOO_MANY_REDIRECTS, INSECURE_REDIRECT, NO_LOCATION, HTTP, TYPE, TOO_LARGE, TIMEOUT, IO }

    class Response(val status: Int, val body: ByteArray, val failure: Failure = Failure.NONE, val detail: String = "",
        val etag: String = "", val lastModified: String = "") {
        val ok get() = failure == Failure.NONE
    }

    fun get(request: Request, cancelled: () -> Boolean = { false }): Response {
        val started = System.currentTimeMillis()
        fun fail(f: Failure, status: Int = 0, detail: String = "") = Response(status, ByteArray(0), f, detail)
        var current = request.url
        var connection: HttpURLConnection? = null
        try {
            for (hop in 0..request.maxRedirects) {
                checkCancel(cancelled)
                val target = parse(current, request.requireHttps) ?: return fail(Failure.BAD_URL)
                val allowPrivate = request.userProvided && (hop == 0 || request.privateRedirects)
                AddressGuard.resolve(target.host, allowPrivate, resolver)
                val c = open(target)
                connection = c
                c.connectTimeout = request.connectTimeoutMs; c.readTimeout = request.readTimeoutMs
                c.instanceFollowRedirects = false; c.useCaches = false
                request.headers.forEach { (k, v) -> c.setRequestProperty(k, v) }
                fun safeValidator(value: String?) = value.orEmpty().takeIf { it.length <= 512 && it.none(Char::isISOControl) }.orEmpty()
                val tag = if (hop == 0) safeValidator(request.ifNoneMatch) else ""
                val modified = if (hop == 0) safeValidator(request.ifModifiedSince) else ""
                if (tag.isNotEmpty()) c.setRequestProperty("If-None-Match", tag)
                if (modified.isNotEmpty()) c.setRequestProperty("If-Modified-Since", modified)
                val code = c.responseCode
                if (code == 304) {
                    if (tag.isEmpty() && modified.isEmpty()) return fail(Failure.HTTP, code, "Unsolicited 304")
                    return Response(code, ByteArray(0), etag = safeValidator(c.getHeaderField("ETag")), lastModified = safeValidator(c.getHeaderField("Last-Modified")))
                }
                if (code in 300..399) {
                    val location = c.getHeaderField("Location") ?: return fail(Failure.NO_LOCATION, code)
                    val next = runCatching { URL(target, location.trim()) }.getOrNull() ?: return fail(Failure.BAD_URL, code)
                    // Переход с HTTPS на HTTP не выполняется: он открыл бы содержимое и адрес сети.
                    if (target.protocol.equals("https", true) && !next.protocol.equals("https", true)) return fail(Failure.INSECURE_REDIRECT, code)
                    current = next.toString()
                    c.disconnect()
                    continue
                }
                if (code !in 200..299) { runCatching { c.errorStream?.close() }; return fail(Failure.HTTP, code) }
                if (!request.acceptType(c.contentType.orEmpty().lowercase())) return fail(Failure.TYPE, code)
                val out = ByteArrayOutputStream()
                c.inputStream.use { input ->
                    val buffer = ByteArray(16 * 1024)
                    while (true) {
                        checkCancel(cancelled)
                        if (System.currentTimeMillis() - started > request.deadlineMs) {
                            if (request.truncate) break
                            return fail(Failure.TIMEOUT, code)
                        }
                        val n = input.read(buffer); if (n < 0) break
                        if (out.size() + n > request.maxBytes) {
                            if (!request.truncate) return fail(Failure.TOO_LARGE, code)
                            out.write(buffer, 0, request.maxBytes - out.size()); break
                        }
                        out.write(buffer, 0, n)
                    }
                }
                return Response(code, out.toByteArray(),
                    etag = if (hop == 0 && !request.truncate) safeValidator(c.getHeaderField("ETag")) else "",
                    lastModified = if (hop == 0 && !request.truncate) safeValidator(c.getHeaderField("Last-Modified")) else "")
            }
            return fail(Failure.TOO_MANY_REDIRECTS)
        } catch (e: InterruptedException) { throw e
        } catch (e: AddressGuard.BlockedAddress) { return fail(Failure.BLOCKED, detail = e.message.orEmpty())
        } catch (e: IOException) { return fail(Failure.IO, detail = e.javaClass.simpleName)
        } catch (e: RuntimeException) { return fail(Failure.IO, detail = e.javaClass.simpleName)
        } finally { connection?.disconnect() }
    }

    private fun checkCancel(cancelled: () -> Boolean) {
        if (cancelled() || Thread.currentThread().isInterrupted) throw InterruptedException()
    }

    companion object {
        /** Keep resolution and transport on the same Android network selected for a diagnostic run. */
        fun onNetwork(network: Network): SafeHttp = SafeHttp(network::getAllByName) { target ->
            network.openConnection(target, Proxy.NO_PROXY) as HttpURLConnection
        }

        /**
         * Разбор терпим к ссылкам из публичных источников: `_` в имени узла, национальные домены и
         * незакодированные `| { }` или пробелы допустимы, как в java.net.URL. Схема, узел и отсутствие
         * пароля в адресе проверяются строго.
         */
        fun parse(url: String, requireHttps: Boolean): URL? = runCatching {
            val u = URL(url.trim())
            val scheme = u.protocol.lowercase()
            if ((scheme == "https" || (!requireHttps && scheme == "http")) && u.host.isNotBlank() && u.userInfo == null) u else null
        }.getOrNull()

        fun validUrl(url: String, requireHttps: Boolean): Boolean = parse(url, requireHttps) != null
    }
}
