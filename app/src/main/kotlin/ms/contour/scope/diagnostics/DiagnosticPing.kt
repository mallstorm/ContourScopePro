package ms.contour.scope.diagnostics

import android.net.Network
import android.os.Build
import ms.contour.scope.ip.IpIcmpProbe
import java.net.InetAddress
import java.net.InetSocketAddress

internal data class PingEvidence(val method: String, val sent: Int, val times: List<Double>) {
    val text: String get() = "$method · ответов ${times.size}/$sent" +
        if (times.isEmpty()) " · нет ответа" else " · среднее ${times.average().toInt()} мс · минимум ${times.min().toInt()} мс"
}

internal object DiagnosticPing {
    fun run(network: Network, ip: String, port: Int, guard: () -> Unit): List<PingEvidence> {
        val address = InetAddress.getByName(ip)
        if (!BlockingProbe.isPublic(address)) return emptyList()
        val results = mutableListOf<PingEvidence>()
        if (Build.VERSION.SDK_INT >= 31) {
            val icmp = mutableListOf<Double>()
            var supported = true
            repeat(3) {
                guard()
                if (supported) {
                    val reply = runCatching { IpIcmpProbe.hop(network, address, 64) }.getOrNull()
                    if (reply == null) supported = false else if (reply.reached) icmp += reply.ms
                }
            }
            if (supported) results += PingEvidence("ICMP ping", 3, icmp)
        }
        if (results.none { it.times.isNotEmpty() }) {
            val tcp = mutableListOf<Double>()
            repeat(3) {
                guard()
                val started = System.nanoTime()
                val ok = runCatching {
                    network.socketFactory.createSocket().use { it.connect(InetSocketAddress(address, port), 1500) }
                }.isSuccess
                if (ok) tcp += (System.nanoTime() - started) / 1e6
            }
            results += PingEvidence("TCP:$port (не ICMP)", 3, tcp)
        }
        guard()
        return results
    }
}
