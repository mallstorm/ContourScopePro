package pro.sitescope.app.uce

/**
 * Ретранслятор для VPN: Xray подключается к локальному SOCKS5 с паролем, а тот выходит наружу
 * через HTTPS-, SOCKS4- или SOCKS4a-прокси. Только TCP; слушает только 127.0.0.1.
 */
class VpnRelay(private val port: Int, private val user: String, private val password: String) {
    private var gateway: LocalGateway? = null

    /** Направляет ретранслятор на [upstream] и возвращает ссылку профиля для Xray. */
    @Synchronized fun start(upstream: Upstream): String {
        val active = gateway ?: LocalGateway(GatewayConfig(httpPort = 0, socksPort = port, lan = false, user = user, password = password, maxClients = 256))
            .also { it.start(); gateway = it }
        active.upstream = upstream
        return "socks5://$user:$password@127.0.0.1:${active.socksPort}#UCE%20relay"
    }

    @Synchronized fun stop() { gateway?.stop(); gateway = null }
}
