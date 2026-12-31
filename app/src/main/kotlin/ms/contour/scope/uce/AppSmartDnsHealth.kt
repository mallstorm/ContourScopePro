package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager
import java.util.concurrent.Executors

internal object AppSmartDnsHealth {
    /** Provider check is not proof that the signed-in destination app is working. */
    private fun checkSmartDns(binding: ScanNetworkBinding, smart: AppSmartDnsRuntime): ExitCheck {
        val network = binding.network
        if (!binding.available())return ExitCheck(false,"Smart DNS: физическая сеть изменилась")
        val host = smart.policy.domains.firstOrNull() ?: "chatgpt.com"
        val profile = ms.contour.scope.smartdns.DnsProfile(smart.policy.providerId, smart.policy.providerId, smart.doh, null)
        val resolved = ms.contour.scope.smartdns.SmartDnsClient.resolve(network, profile, host)
        return if (resolved.ips.isNotEmpty()) ExitCheck(true, "${smart.policy.providerId} · DoH отвечает для $host · проверьте вход в приложении")
            else ExitCheck(false, "${smart.policy.providerId} · DoH не вернул адрес для $host · ${resolved.details}")
    }

    /** Each card is checked against its own chosen provider and its own domains, not the global first one. */
    fun checkSmartCards(context: Context, cards: List<AppRoute>, providers: List<AppSmartDnsRuntime>, parallelism: Int): Map<String, ExitCheck> {
        val manager=context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return emptyMap()
        val binding=ScanNetworkBinding.select(manager) ?: return emptyMap()
        val before=AppServiceChecks.networkKey(manager,binding)
        if(before.isBlank())return emptyMap()
        val byProvider = providers.associateBy { it.policy.providerId }
        val work = cards.mapNotNull { card -> card.smartDns?.let { policy ->
            byProvider[policy.providerId]?.let { card.id to it.copy(policy = policy) }
        } }
        if (work.isEmpty()) return emptyMap()
        val pool = Executors.newFixedThreadPool(minOf(parallelism, work.size))
        return try {
            val result=pool.invokeAll(work.map { (id, runtime) -> java.util.concurrent.Callable {
                id to checkSmartDns(binding, runtime)
            } }).associate { it.get() }
            if(binding.available() && ScanNetworkBinding.select(manager)?.network==binding.network &&
                AppServiceChecks.networkKey(context)==before)result else emptyMap()
        } finally { pool.shutdownNow() }
    }

}
