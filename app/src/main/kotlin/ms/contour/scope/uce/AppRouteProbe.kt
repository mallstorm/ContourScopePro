package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager
import java.util.concurrent.Executors

internal data class ExitCheck(val ok: Boolean, val text: String)

/** Exit health probes used by the routing service. */
internal object AppRouteProbe {
    fun exitIp(via: Upstream?, dialer: ProxyDialer? = null): Pair<Pair<String, String>?, String> {
        var reason = "нет ответа"
        for (target in TargetManager.BUILT_IN.filter { it.category == TargetCategory.EXIT_IP }) {
            if (Thread.currentThread().isInterrupted) break
            try {
                val response = ProxyClient.fetch(via, target.url, 8000, dialer=dialer)
                val parsed = if (response.code == 200) TargetManager.parseExit(response.body) else null
                if (parsed != null) return parsed to ""
                reason = "ответ ${response.code}"
            } catch (e: Exception) { reason = e.message ?: e.javaClass.simpleName }
        }
        return null to reason
    }

    /** Physical baseline, never the Android default VPN socket by accident. */
    fun directExitIp(context: Context): Pair<Pair<String,String>?,String> {
        val manager=context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
            ?: return null to "Основная сеть недоступна"
        val binding=ScanNetworkBinding.select(manager) ?: return null to "Физическая сеть не определена"
        val before=AppServiceChecks.networkKey(manager,binding)
        if(before.isBlank() || !binding.available())return null to "Основная сеть недоступна"
        val result=exitIp(null,binding.dialer)
        return if(binding.available() && ScanNetworkBinding.select(manager)?.network==binding.network && AppServiceChecks.networkKey(context)==before)
            result else null to "Сеть сменилась во время проверки"
    }

    /** Выход проверяется через работающее ядро: тем же сервером, которым идёт приложение. */
    fun checkExit(index: Int, probe: AppProbe, targets: List<ServiceTarget> = emptyList(),
                  serverId: Long = 0, network: String = "", direct: Boolean = false, cloudWarp: Boolean = false, warpTransport:String = ""): ExitCheck {
        val via = Upstream(Protocol.SOCKS5, "127.0.0.1", probe.port, probe.user, probe.password)
        fun serviceSamples(): List<ServiceSample> = ServiceQuality.next(network, serverId, targets).map { target ->
            AppServiceChecks.sample(via, target).also { ServiceQuality.record(network, serverId, it) }
        }
        if (direct) {
            val samples=serviceSamples()
            return ExitCheck(samples.any { it.code != null },samples.joinToString(" · ") { it.text })
        }
        val started = System.nanoTime()
        if (cloudWarp) {
            val trace = CloudWarp.verify(via) ?: return ExitCheck(false,"Cloudflare WARP не подтверждён")
            val millis = (System.nanoTime() - started) / 1_000_000
            val services = serviceSamples().joinToString(" · ") { it.text }
            val summary = "WARP ${warpTransport.ifBlank { "WireGuard" }} подтверждён · ${trace.ip} ${trace.country} · $millis мс"
            return ExitCheck(true, if (services.isNotEmpty()) "$summary · $services" else summary)
        }
        val (found, reason) = exitIp(via)
        val took = (System.nanoTime() - started) / 1_000_000
        // A bare DoH endpoint GET is not a DNS query. Demand the documented 204 HTTPS control.
        val target = TargetManager.BUILT_IN.filter { it.category == TargetCategory.CONNECTIVITY }
            .let { list -> if(list.isEmpty())null else list[index.coerceAtLeast(0)%list.size] }
        val control = try {
            val response = target?.let { ProxyClient.fetch(via,it.url,8000) }
            response?.code == 204
        } catch (_: Exception) { false }
        val ok = found != null || control
        val proof = if(found!=null) "Отвечает за $took мс · выход ${found.first} ${found.second}".trim()
            else if(control) "Контрольный HTTPS 204 · выходной IP не определён"
            else "Выход не подтверждён: $reason"
        val text = proof + if(control) " · HTTPS подтверждён" else " · контрольный HTTPS не подтверждён"
        val services = if(ok) serviceSamples().joinToString(" · ") { it.text } else ""
        return ExitCheck(ok, if (services.isNotEmpty()) "$text · $services" else text)
    }
    fun checkMany(checked: List<AppExit>, probes: List<AppProbe>, hints: List<List<ServiceTarget>>, key: String, parallel: Int): Map<Int, ExitCheck> {
        ServiceQuality.begin(key)
        val wanted = checked.indices.filter { !checked[it].dead && it < probes.size && (!checked[it].direct || hints.getOrNull(it).orEmpty().isNotEmpty()) }
        if (wanted.isEmpty()) return emptyMap()
        val pool = Executors.newFixedThreadPool(minOf(parallel, wanted.size))
        return try {
            val done = pool.invokeAll(wanted.map { i -> java.util.concurrent.Callable { i to AppRouteProbe.checkExit(i, probes[i], hints.getOrNull(i).orEmpty(), checked[i].serverId, key, checked[i].direct, checked[i].cloudWarp, checked[i].warpTransport) } })
            done.associate { it.get() }
        } finally { pool.shutdownNow() }
    }

}
