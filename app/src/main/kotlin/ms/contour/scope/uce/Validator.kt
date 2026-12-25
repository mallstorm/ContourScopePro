package ms.contour.scope.uce

import ms.contour.scope.network.AddressGuard
import kotlinx.coroutines.delay
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.Dispatchers
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.UnknownHostException
import javax.net.ssl.SSLException

fun interface ServerValidator {
    suspend fun check(server: ServerRecord): CheckResult

    /** Очередь DNS: отсев имён, которые не разрешаются или ведут по запрещённому адресу. */
    suspend fun resolve(server: ServerRecord): CheckResult? = null

    /** Дешёвый отсев до полной проверки. Возвращает отказ или null, если проверять дальше. */
    suspend fun precheck(server: ServerRecord): CheckResult? = null

    /** Полная проверка сервера, уже прошедшего [precheck]. */
    suspend fun checkPrechecked(server: ServerRecord): CheckResult = check(server)
}

/** Результат работы транспортного движка для VPN-профиля. */
data class EngineProof(val verified: Boolean, val inconclusive: Boolean, val delayMs: Long, val reason: String)

fun interface EngineProbe { fun probe(server: ServerRecord, timeoutMs: Int): EngineProof }

/**
 * Многоуровневая проверка классических прокси реальными запросами:
 * DNS → TCP → протокольное рукопожатие → HTTPS с проверкой сертификата (или обычный HTTP) → выходной IP → анонимность.
 */
class ProxyValidator(
    private val targets: TargetManager,
    private val timeoutMs: () -> Int,
    private val referenceIp: () -> String,
    private val resolver: (String) -> Array<InetAddress> = InetAddress::getAllByName,
    private val deepAnonymity: Boolean = true,
    private val dialer: ProxyDialer? = null,
    private val networkAvailable: () -> Boolean = { true }
) : ServerValidator {
    private fun unavailable() = CheckResult(Outcome.INCONCLUSIVE, reason = "Выбранная физическая сеть недоступна")

    private suspend fun resolveGuarded(server: ServerRecord): Pair<InetAddress?, CheckResult?> = try {
        runInterruptible(Dispatchers.IO) { AddressGuard.resolve(server.host, server.userProvided, resolver) } to null
    } catch (e: AddressGuard.BlockedAddress) {
        null to CheckResult(Outcome.FAILURE, reason = e.message.orEmpty(), quarantine = true)
    } catch (e: UnknownHostException) {
        null to CheckResult(Outcome.FAILURE, reason = "DNS: имя не разрешается")
    }

    private suspend fun connectTcp(address: InetAddress, port: Int, timeout: Int): CheckResult? = try {
        runInterruptible(Dispatchers.IO) { (dialer?.socket?.invoke() ?: Socket()).use { it.connect(InetSocketAddress(address, port), timeout) } }
        null
    } catch (e: IOException) {
        CheckResult(Outcome.FAILURE, reason = "TCP-порт недоступен")
    }

    override suspend fun resolve(server: ServerRecord): CheckResult? = if (networkAvailable()) resolveGuarded(server).second else unavailable()

    override suspend fun precheck(server: ServerRecord): CheckResult? {
        if (!networkAvailable()) return unavailable()
        val (address, refused) = resolveGuarded(server)
        return refused ?: connectTcp(address!!, server.port, timeoutMs())
    }

    override suspend fun check(server: ServerRecord) = verify(server, tcpDone = false)

    override suspend fun checkPrechecked(server: ServerRecord) = verify(server, tcpDone = true)

    private suspend fun verify(server: ServerRecord, tcpDone: Boolean): CheckResult {
        if (!networkAvailable()) return unavailable()
        val timeout = timeoutMs()
        // Адрес разрешается и проверяется заново: между очередями он мог измениться.
        val (resolved, refused) = resolveGuarded(server)
        if (refused != null) return refused
        val address = resolved!!
        if (!tcpDone) connectTcp(address, server.port, timeout)?.let { return it }
        val upstream = try { Upstream.fromLink(server.link, address) } catch (e: IllegalArgumentException) {
            return CheckResult(Outcome.INCONCLUSIVE, reason = "Не удалось прочитать параметры прокси")
        }

        var reason = ""
        var https = false
        var latency = -1L
        for (target in targets.pick(TargetCategory.HTTPS, 2)) {
            delay(targets.reserve(target))
            val started = System.nanoTime()
            try {
                val response = runInterruptible(Dispatchers.IO) { ProxyClient.fetch(upstream, target.url, timeout, dialer = dialer) }
                if (response.code == target.expectCode) { https = true; latency = (System.nanoTime() - started) / 1_000_000; break }
                reason = "HTTPS-тест вернул ${response.code}"
            } catch (e: ProxyAuthException) {
                return CheckResult(Outcome.FAILURE, reason = e.message.orEmpty())
            } catch (e: SSLException) {
                reason = "TLS: сертификат или рукопожатие через прокси не прошли проверку"
            } catch (e: IOException) {
                reason = e.message ?: "Нет ответа через прокси"
            }
        }
        if (!https) {
            for (target in targets.pick(TargetCategory.HTTP, 2)) {
                delay(targets.reserve(target))
                val started = System.nanoTime()
                try {
                    val response = runInterruptible(Dispatchers.IO) { ProxyClient.fetch(upstream, target.url, timeout, dialer = dialer) }
                    // Только ожидаемый код: страница-заглушка с 200 не считается работой прокси.
                    if (response.code == target.expectCode) { latency = (System.nanoTime() - started) / 1_000_000; break }
                    reason = "HTTP-тест вернул ${response.code} вместо ${target.expectCode}"
                } catch (e: ProxyAuthException) {
                    return CheckResult(Outcome.FAILURE, reason = e.message.orEmpty())
                } catch (e: IOException) { reason = e.message ?: "Нет ответа через прокси" }
            }
        }
        if (latency < 0) return CheckResult(Outcome.FAILURE, reason = reason.ifEmpty { "Трафик через прокси не проходит" }, https = false)

        var exitIp = ""; var country = ""
        for (target in targets.pick(TargetCategory.EXIT_IP, 2)) {
            if (!https) break
            delay(targets.reserve(target))
            val parsed = runCatching { runInterruptible(Dispatchers.IO) { ProxyClient.fetch(upstream, target.url, timeout, dialer = dialer) } }
                .getOrNull()?.takeIf { it.code == 200 }?.let { TargetManager.parseExit(it.body) }
            if (parsed != null) { exitIp = parsed.first; country = parsed.second; break }
        }
        var anonymity = Anonymity.UNKNOWN
        val own = referenceIp()
        if (deepAnonymity && own.isNotEmpty() && exitIp.isNotEmpty()) {
            var headers: Map<String, String>? = null
            for (target in targets.pick(TargetCategory.HEADERS, 2)) {
                delay(targets.reserve(target))
                headers = runCatching { runInterruptible(Dispatchers.IO) { ProxyClient.fetch(upstream, target.url, timeout, dialer = dialer) } }
                    .getOrNull()?.takeIf { it.code == 200 }?.let { TargetManager.parseHeaders(it.body) }
                if (headers != null) break
            }
            anonymity = AnonymityClassifier.classify(own, exitIp, headers)
        }
        return CheckResult(Outcome.SUCCESS, latency, https = https, exitIp = exitIp, country = country, anonymity = anonymity)
    }
}

/** VPN-профили проверяются своим движком в изолированном режиме; открытый порт успехом не считается. */
class EngineValidator(private val probe: EngineProbe, private val timeoutMs: () -> Int) : ServerValidator {
    override suspend fun check(server: ServerRecord): CheckResult {
        val proof = runInterruptible(Dispatchers.IO) { probe.probe(server, timeoutMs()) }
        return when {
            proof.verified -> CheckResult(Outcome.SUCCESS, proof.delayMs, https = true)
            proof.inconclusive -> CheckResult(Outcome.INCONCLUSIVE, reason = proof.reason)
            else -> CheckResult(Outcome.FAILURE, reason = proof.reason)
        }
    }
}
