package ms.contour.scope.smartdns

import java.io.IOException
import java.net.InetAddress
import java.util.concurrent.CancellationException
import ms.contour.scope.diagnostics.BlockingProbe

internal class SmartDnsHttpError(message: String) : IOException(message)

internal object SmartDnsPreflight {
    const val HOST = "example.com"
    data class Result(val ok: Boolean, val detail: String)

    // One neutral A query; never label a provider OK without a usable result.
    fun check(query: () -> List<InetAddress>): Result = try {
        val addresses = query()
        when {
            addresses.isEmpty() -> Result(false, "$HOST: ответ без IPv4-адреса")
            addresses.none(BlockingProbe::isPublic) -> Result(false, "$HOST: только непубличные адреса")
            else -> Result(true, "$HOST: DNS отвечает")
        }
    } catch (e: Exception) {
        if (e is CancellationException || e is InterruptedException) throw e
        val detail = if (e is DnsResponseError || e is SmartDnsHttpError)
            e.message ?: "Не удалось получить DNS-ответ"
        else transportDetail(e.javaClass.simpleName)
        Result(false, detail)
    }

    fun transportDetail(kind: String): String = when {
        kind.contains("Handshake", true) || kind.contains("SSL", true) ||
            kind.contains("TLS", true) || kind.contains("Certificate", true) -> "Ошибка TLS при подключении к DNS-провайдеру"
        kind.contains("Timeout", true) || kind.contains("Deadline", true) -> "DNS-провайдер не ответил вовремя"
        kind.contains("UnknownHost", true) || kind.contains("resolve", true) -> "Не удалось найти IP DNS-провайдера"
        kind.contains("Connect", true) || kind.contains("Route", true) || kind.contains("Socket", true) ->
            "Не удалось подключиться к DNS-провайдеру"
        else -> "Не удалось получить DNS-ответ"
    }
}
