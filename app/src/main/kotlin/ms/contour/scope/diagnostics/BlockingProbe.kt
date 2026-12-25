package ms.contour.scope.diagnostics

import java.io.EOFException
import java.net.IDN
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NoRouteToHostException
import java.net.ConnectException
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URI
import java.net.UnknownHostException
import java.security.cert.CertificateException
import java.util.Locale
import java.util.concurrent.CancellationException
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLException
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

internal data class ProbeTarget(val host: String, val port: Int, val secure: Boolean, val label: String = "") {
    val endpoint: String get() = "${if (secure) "https" else "http"}://$host:$port/"
    val hostHeader: String get() = if (port == if (secure) 443 else 80) host else "$host:$port"

    companion object {
        /** Diagnostic requests target public web roots only. Never copy a path, credentials or token. */
        fun parse(input: String): ProbeTarget? = runCatching {
            val value = input.trim()
            require(value.length in 1..300)
            val uri = URI(if ("://" in value) value else "https://$value")
            val protocol = uri.scheme.lowercase(Locale.ROOT)
            require(protocol in listOf("https", "http"))
            require(uri.rawAuthority != null && uri.rawUserInfo == null && uri.rawQuery == null && uri.rawFragment == null)
            require(uri.rawPath.isNullOrEmpty() || uri.rawPath == "/")
            val authority = uri.rawAuthority.split(':')
            require(authority.size <= 2)
            val host = IDN.toASCII(authority[0].trimEnd('.'), IDN.USE_STD3_ASCII_RULES).lowercase(Locale.ROOT)
            require(host.length <= 253 && '.' in host && host.substringAfterLast('.').any(Char::isLetter))
            require(!host.endsWith(".local") && !host.endsWith(".localhost") && !host.endsWith(".internal"))
            val secure = protocol == "https"
            val port = authority.getOrNull(1)?.let { raw ->
                require(raw.isNotEmpty() && raw.all { it in '0'..'9' })
                raw.toInt().also { require(it == 80 || it == 443) }
            } ?: if (secure) 443 else 80
            require(port == if (secure) 443 else 80)
            ProbeTarget(host, port, secure)
        }.getOrNull()
    }
}

internal enum class Stage { DNS, TCP, TLS, HTTP }
internal enum class Reading { OK, NO_ADDRESS, TIMEOUT, NO_ROUTE, REFUSED, RESET, TLS_CERTIFICATE, TLS_FAILURE, INVALID_HTTP, ERROR, NON_PUBLIC }

internal data class ProbeStep(val stage: Stage, val reading: Reading, val ms: Long, val detail: String = "", val http: Int? = null)
internal data class AddressProbe(val ip: String, val ipv6: Boolean, val steps: List<ProbeStep>)
internal data class HostProbe(val target: ProbeTarget, val dns: ProbeStep, val addresses: List<AddressProbe>, val omitted: Int)
internal enum class Assessment { REACHABLE, HTTP_DENIED, HTTP_ERROR, CERTIFICATE, TLS_INTERRUPTED, TCP_UNREACHABLE, DNS_FAILED, NO_PUBLIC_IP, MIXED, INCONCLUSIVE }
internal enum class ServiceStatus { RESPONDED, PARTIAL, ACCESS_DENIED, NO_HTTP_RESPONSE }
internal data class Service(val title: String, val group: String, val targets: List<ProbeTarget>)

internal object BlockingProbe {
    fun assess(probe: HostProbe): Assessment {
        if (probe.dns.reading == Reading.NON_PUBLIC) return Assessment.NO_PUBLIC_IP
        if (probe.dns.reading != Reading.OK) return Assessment.DNS_FAILED
        val paths = probe.addresses.map { address ->
            val step = address.steps.lastOrNull() ?: return@map Assessment.INCONCLUSIVE
            when {
                step.http in setOf(401, 403, 407, 429, 451) -> Assessment.HTTP_DENIED
                step.http != null && step.http >= 500 -> Assessment.HTTP_ERROR
                step.http != null -> Assessment.REACHABLE
                step.reading == Reading.TLS_CERTIFICATE -> Assessment.CERTIFICATE
                step.stage == Stage.TCP -> Assessment.TCP_UNREACHABLE
                step.stage == Stage.TLS -> Assessment.TLS_INTERRUPTED
                else -> Assessment.INCONCLUSIVE
            }
        }.distinct()
        return when (paths.size) { 0 -> Assessment.INCONCLUSIVE; 1 -> paths[0]; else -> Assessment.MIXED }
    }

    fun serviceStatus(probes: List<HostProbe>): ServiceStatus {
        val codes = probes.map { probe -> probe.addresses.flatMap { it.steps }.mapNotNull { it.http } }
        if (codes.all { it.isEmpty() }) return ServiceStatus.NO_HTTP_RESPONSE
        if (codes.all { row -> row.isNotEmpty() && row.all { it in setOf(401, 403, 407, 429, 451) } }) return ServiceStatus.ACCESS_DENIED
        if (probes.all { assess(it) == Assessment.REACHABLE }) return ServiceStatus.RESPONDED
        return ServiceStatus.PARTIAL
    }

    /** A paired result is evidence of a difference, not identification of who caused it. */
    fun compare(current: HostProbe, reference: HostProbe): String? {
        if (current.target != reference.target || assess(reference) != Assessment.REACHABLE) return null
        if (current.dns.reading != Reading.OK) return "В другом замере узел ответил, в этом сбой на этапе DNS."
        val referenceOk = reference.addresses.filter { it.steps.any { s -> s.http in 200..399 } }.map { it.ip }.toSet()
        val diff = current.addresses.firstOrNull { it.ip in referenceOk && it.steps.lastOrNull()?.reading != Reading.OK }
        if (diff != null) {
            val end = diff.steps.lastOrNull() ?: return null
            return "Один и тот же IP отвечал в другом замере; сейчас сбой на этапе ${end.stage}."
        }
        if (assess(current) != Assessment.REACHABLE) return "В другом замере веб-узел ответил; отличие может быть связано с сетью, адресом, временем или правилами сервера."
        return null
    }

    /** Evidence excludes paths, query strings, response bodies, headers, credentials and account state. */
    fun report(networkLabel: String, probes: List<HostProbe>): String = buildString {
        appendLine("ContourScope Pro · Диагностика блокировок")
        appendLine("Сеть: $networkLabel")
        appendLine("Без авторизации; HTTP/1.1; переходы по редиректам не выполнялись.")
        probes.forEach { p ->
            appendLine("${p.target.endpoint} — ${BlockingExplanation.explain(p).title}")
            appendLine("  ${BlockingExplanation.explain(p).reason}")
            appendLine("  DNS · ${p.dns.reading} · ${p.dns.ms} мс · ${p.dns.detail}")
            p.addresses.forEach { a ->
                appendLine("  ${a.ip} · ${if (a.ipv6) "IPv6" else "IPv4"}")
                a.steps.forEach { s -> appendLine("    ${s.stage} · ${s.reading} · ${s.ms} мс · ${s.detail}") }
            }
            if (p.omitted > 0) appendLine("  Не проверено адресов: ${p.omitted}")
        }
        appendLine("Единичный сбой не доказывает блокировку, DPI или виновника.")
    }

    /** Limit to two IPs per family, preserving both families on dual-stack sites. */
    fun probe(
        target: ProbeTarget,
        resolve: (String) -> List<InetAddress>,
        socket: () -> Socket,
        cancel: () -> Unit,
        timeoutMs: Int = 2500,
        allowLocalForFixture: Boolean = false,
        onStep: (String?, ProbeStep) -> Unit = { _, _ -> },
    ): HostProbe {
        cancel()
        val dnsStart = System.nanoTime()
        val all = try { resolve(target.host).distinct() } catch (e: Exception) {
            val failed = failure(Stage.DNS, dnsStart, e)
            onStep(null, failed)
            return HostProbe(target, failed, emptyList(), 0)
        }
        cancel()
        if (all.isEmpty()) {
            val failed = ProbeStep(Stage.DNS, Reading.NO_ADDRESS, ms(dnsStart))
            onStep(null, failed)
            return HostProbe(target, failed, emptyList(), 0)
        }
        val public = all.filter { allowLocalForFixture || isPublic(it) }
        val candidates = public.filterIsInstance<Inet4Address>().take(2) + public.filterNot { it is Inet4Address }.take(2)
        val detail = all.joinToString { it.hostAddress.orEmpty().substringBefore('%') }
        val dns = ProbeStep(Stage.DNS, if (public.isEmpty()) Reading.NON_PUBLIC else Reading.OK, ms(dnsStart), detail)
        onStep(null, dns)
        val paths = candidates.map {
            cancel()
            val numeric = it.hostAddress.orEmpty().substringBefore('%')
            AddressProbe(numeric, it !is Inet4Address,
                checkAddress(target, it, socket, cancel, timeoutMs) { step -> onStep(numeric, step) })
        }
        return HostProbe(target, dns, paths, all.size - paths.size)
    }

    fun isPublic(ip: InetAddress): Boolean {
        if (ip.isAnyLocalAddress || ip.isLoopbackAddress || ip.isLinkLocalAddress || ip.isSiteLocalAddress || ip.isMulticastAddress) return false
        val bytes = ip.address.map { it.toInt() and 255 }
        return if (ip is Inet4Address) bytes[0] !in listOf(0, 127) && bytes[0] < 224 &&
            !(bytes[0] == 100 && bytes[1] in 64..127) && !(bytes[0] == 198 && bytes[1] in 18..19)
        else bytes[0] in 0x20..0x3f || bytes.take(4) == listOf(0, 0x64, 0xff, 0x9b) // incl. well-known NAT64 prefix
    }

    private fun checkAddress(target: ProbeTarget, ip: InetAddress, create: () -> Socket, cancel: () -> Unit, timeout: Int,
        onStep: (ProbeStep) -> Unit): List<ProbeStep> {
        val results = mutableListOf<ProbeStep>()
        fun record(step: ProbeStep) { results += step; onStep(step) }
        var stage = Stage.TCP
        var start = System.nanoTime()
        try {
            create().use { plain ->
                plain.connect(InetSocketAddress(ip, target.port), timeout)
                plain.soTimeout = timeout
                record(ProbeStep(Stage.TCP, Reading.OK, ms(start)))
                cancel()
                if (target.secure) {
                    stage = Stage.TLS
                    start = System.nanoTime()
                    val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
                    (factory.createSocket(plain, target.host, target.port, false) as SSLSocket).use { tls ->
                        tls.soTimeout = timeout
                        tls.sslParameters = tls.sslParameters.apply {
                            endpointIdentificationAlgorithm = "HTTPS"
                            serverNames = listOf(SNIHostName(target.host))
                        }
                        tls.startHandshake()
                        record(ProbeStep(Stage.TLS, Reading.OK, ms(start), tls.session.protocol))
                        cancel()
                        stage = Stage.HTTP
                        start = System.nanoTime()
                        record(http(tls, target, start, timeout))
                    }
                } else {
                    stage = Stage.HTTP
                    start = System.nanoTime()
                    record(http(plain, target, start, timeout))
                }
            }
        } catch (e: Exception) {
            if (results.lastOrNull()?.stage != stage || e is CancellationException || e is InterruptedException) record(failure(stage, start, e))
        }
        return results
    }

    /** Read only the bounded status line. No redirects, compression, cookies or response bodies. */
    private fun http(socket: Socket, target: ProbeTarget, start: Long, timeout: Int): ProbeStep {
        socket.getOutputStream().apply {
            write("GET / HTTP/1.1\r\nHost: ${target.hostHeader}\r\nUser-Agent: ContourScope-Diagnostics/1\r\nConnection: close\r\n\r\n".toByteArray(Charsets.US_ASCII))
            flush()
        }
        val input = socket.getInputStream().buffered()
        val deadline = start + timeout * 1_000_000L
        repeat(5) {
            val line = StringBuilder()
            while (line.length < 512) {
                val remaining = (deadline - System.nanoTime()) / 1_000_000
                if (remaining <= 0) throw SocketTimeoutException()
                socket.soTimeout = remaining.toInt().coerceAtLeast(1)
                val byte = input.read()
                if (byte < 0) throw EOFException()
                if (byte == 10) break
                line.append(byte.toChar())
            }
            val code = Regex("^HTTP/1\\.[01] ([1-5][0-9]{2})(?: .*|)\r?$").matchEntire(line.toString().trimEnd('\r'))
                ?.groupValues?.get(1)?.toIntOrNull()
            if (code != null && code >= 200) return ProbeStep(Stage.HTTP, Reading.OK, ms(start), "HTTP $code", code)
            if (code == null || code == 101) return ProbeStep(Stage.HTTP, Reading.INVALID_HTTP, ms(start))
            // Discard bounded informational headers before the final status.
            var last = 10
            var empty = false
            for (j in 0 until 8192) {
                val remaining = (deadline - System.nanoTime()) / 1_000_000
                if (remaining <= 0) throw SocketTimeoutException()
                socket.soTimeout = remaining.toInt().coerceAtLeast(1)
                val byte = input.read()
                if (byte < 0) throw EOFException()
                if (byte == 10 && last == 10) { empty = true; break }
                if (byte != 13) last = byte
            }
            if (!empty) return ProbeStep(Stage.HTTP, Reading.INVALID_HTTP, ms(start))
        }
        return ProbeStep(Stage.HTTP, Reading.INVALID_HTTP, ms(start))
    }

    private fun failure(stage: Stage, start: Long, error: Exception): ProbeStep {
        if (error is CancellationException || error is InterruptedException) throw error
        val msg = error.message.orEmpty().lowercase(Locale.ROOT)
        val kind = when {
            error is UnknownHostException -> Reading.NO_ADDRESS
            error is SocketTimeoutException -> Reading.TIMEOUT
            error is NoRouteToHostException || "enetunreach" in msg || "ehostunreach" in msg -> Reading.NO_ROUTE
            generateSequence<Throwable>(error) { it.cause?.takeUnless { cause -> cause === it } }
                .take(8).any { it is CertificateException } || "hostname" in msg || "trust anchor" in msg -> Reading.TLS_CERTIFICATE
            "reset" in msg || "econnreset" in msg -> Reading.RESET
            error is ConnectException && ("refused" in msg || "econnrefused" in msg) -> Reading.REFUSED
            error is SSLException -> Reading.TLS_FAILURE
            error is EOFException -> if (stage == Stage.HTTP) Reading.INVALID_HTTP else Reading.ERROR
            else -> Reading.ERROR
        }
        return ProbeStep(stage, kind, ms(start), error.javaClass.simpleName)
    }

    private fun ms(start: Long): Long = (System.nanoTime() - start) / 1_000_000
}
