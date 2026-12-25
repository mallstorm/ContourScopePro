package ms.contour.scope.uce

internal data class ExitCheck(val ok: Boolean, val text: String)

/** Exit health probes used by the routing service. */
internal object AppRouteProbe {
    fun exitIp(via: Upstream?): Pair<Pair<String, String>?, String> {
        var reason = "нет ответа"
        for (target in TargetManager.BUILT_IN.filter { it.category == TargetCategory.EXIT_IP }) {
            if (Thread.currentThread().isInterrupted) break
            try {
                val response = ProxyClient.fetch(via, target.url, 8000)
                val parsed = if (response.code == 200) TargetManager.parseExit(response.body) else null
                if (parsed != null) return parsed to ""
                reason = "ответ ${response.code}"
            } catch (e: Exception) { reason = e.message ?: e.javaClass.simpleName }
        }
        return null to reason
    }

    /** Выход проверяется через работающее ядро: тем же сервером, которым идёт приложение. */
    fun checkExit(index: Int, probe: AppProbe, targets: List<ServiceTarget> = emptyList(),
                  serverId: Long = 0, network: String = "", direct: Boolean = false): ExitCheck {
        val via = Upstream(Protocol.SOCKS5, "127.0.0.1", probe.port, probe.user, probe.password)
        fun serviceText(): String = ServiceQuality.next(network, serverId, targets).map { target ->
            AppServiceChecks.sample(via, target).also { ServiceQuality.record(network, serverId, it) }.text
        }.joinToString(" · ")
        if (direct) return ExitCheck(true, serviceText())
        val started = System.nanoTime()
        val (found, reason) = exitIp(via)
        val took = (System.nanoTime() - started) / 1_000_000
        // Достаточно любого HTTP-ответа: проверяется, пропускает ли сервер соединение с DNS.
        val dns = try {
            val response = ProxyClient.fetch(via, AppRouteConfig.dnsUrl(index), 8000)
            if (response.code in 200..299) "" else "DNS через сервер: HTTP ${response.code}"
        }
            catch (e: Exception) { "DNS через сервер недоступен: ${e.message ?: e.javaClass.simpleName}" }
        // Сервис «мой IP» может быть недоступен через рабочий прокси: ответ DNS тоже подтверждает связь.
        val ok = found != null || dns.isEmpty()
        val text = (if (found != null) "Отвечает за $took мс · выход ${found.first} ${found.second}".trim()
            else if (ok) "Отвечает, выходной IP не определён: $reason" else "Не отвечает: $reason") +
            (if (dns.isEmpty()) "" else " · $dns")
        val services = if (ok) serviceText() else ""
        return ExitCheck(ok, if (services.isNotEmpty()) "$text · $services" else text)
    }
}
