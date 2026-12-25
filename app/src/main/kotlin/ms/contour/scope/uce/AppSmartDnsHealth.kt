package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager
import java.util.concurrent.Executors

internal object AppSmartDnsHealth {
    /** Provider check is not proof that the signed-in destination app is working. */
    private fun checkSmartDns(context: Context, smart: AppSmartDnsRuntime): ExitCheck {
        val connectivity = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val network = connectivity.activeNetwork?.takeIf {
            connectivity.getNetworkCapabilities(it)?.hasTransport(android.net.NetworkCapabilities.TRANSPORT_VPN) == false
        } ?: return ExitCheck(false, "Smart DNS: основная сеть недоступна")
        val host = smart.policy.domains.firstOrNull() ?: "chatgpt.com"
        val profile = ms.contour.scope.smartdns.DnsProfile(smart.policy.providerId, smart.policy.providerId, smart.doh, null)
        val resolved = ms.contour.scope.smartdns.SmartDnsClient.resolve(network, profile, host)
        return if (resolved.ips.isNotEmpty()) ExitCheck(true, "${smart.policy.providerId} · DoH отвечает для $host · проверьте вход в приложении")
            else ExitCheck(false, "${smart.policy.providerId} · DoH не вернул адрес для $host · ${resolved.details}")
    }

    /** Each card is checked against its own chosen provider and its own domains, not the global first one. */
    fun checkSmartCards(context: Context, cards: List<AppRoute>, providers: List<AppSmartDnsRuntime>, parallelism: Int): Map<String, ExitCheck> {
        val byProvider = providers.associateBy { it.policy.providerId }
        val work = cards.mapNotNull { card -> card.smartDns?.let { policy ->
            byProvider[policy.providerId]?.let { card.id to it.copy(policy = policy) }
        } }
        if (work.isEmpty()) return emptyMap()
        val pool = Executors.newFixedThreadPool(minOf(parallelism, work.size))
        return try {
            pool.invokeAll(work.map { (id, runtime) -> java.util.concurrent.Callable {
                id to checkSmartDns(context, runtime)
            } }).associate { it.get() }
        } finally { pool.shutdownNow() }
    }

}
