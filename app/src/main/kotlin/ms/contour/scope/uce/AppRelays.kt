package ms.contour.scope.uce

import android.content.Context
import java.util.UUID

/**
 * Локальные посредники карточек приложений: Xray не подключается к SOCKS4 и SOCKS4a сам, поэтому идёт к ним
 * через вход SOCKS5 на 127.0.0.1 со случайным паролем. Один посредник на сервер; пока сервер нужен, порт и
 * пароль не меняются, иначе пересоздавался бы выход и обрывались соединения. Только TCP.
 */
class AppRelays(private val context: Context? = null) {
    private class Relay(val gateway: LocalGateway, val entry: AppProbe)
    private val live = HashMap<Long, Relay>()
    private class EngineRelay(val core: EngineSocks, val entry: AppProbe)
    private val engines = HashMap<Long, EngineRelay>()

    fun forServer(server: ServerRecord, address: java.net.InetAddress?): AppProbe? {
        if (!AppRoutes.relayed(server.protocol)) return null
        check(server.link.isNotEmpty()) { "Секрет сервера недоступен (Keystore)" }
        if (server.engine != Engine.SINGBOX) return endpoint(server.id, Upstream.fromLink(server.link, address))
        check(server.userProvided) { "Добавьте этот профиль sing-box вручную в «Серверы»" }
        return singBox(server)
    }

    @Synchronized private fun singBox(server: ServerRecord): AppProbe {
        require(server.engine == Engine.SINGBOX && server.userProvided && !server.blocked)
        engines[server.id]?.let { if (it.core.alive) return it.entry else engines.remove(server.id)?.core?.stop() }
        check(engines.size < 8) { "Одновременно доступны до восьми выходов sing-box в карточках" }
        val password = UUID.randomUUID().toString()
        val core = EngineSocks(requireNotNull(context), temporary = true)
        try {
            core.start(server, USER, password)
            if (CloudWarp.isProfile(server)) {
                check(CloudWarp.verify(Upstream(Protocol.SOCKS5, "127.0.0.1", core.port, USER, password)) != null) {
                    "Cloudflare WARP не подтверждён через выбранный профиль"
                }
            }
            return AppProbe(core.port, USER, password, core.transport).also { engines[server.id] = EngineRelay(core, it) }
        } catch (e: Exception) {
            core.stop()
            throw e
        }
    }

    @Synchronized fun endpoint(serverId: Long, upstream: Upstream): AppProbe {
        val relay = live[serverId] ?: run {
            val password = UUID.randomUUID().toString()
            val gateway = LocalGateway(GatewayConfig(httpPort = 0, socksPort = 0, lan = false, user = USER, password = password, maxClients = 256))
            gateway.start()
            Relay(gateway, AppProbe(gateway.socksPort, USER, password)).also { live[serverId] = it }
        }
        // Присвоение обрывает соединения, поэтому только при настоящей смене адреса.
        if (relay.gateway.upstream != upstream) relay.gateway.upstream = upstream
        return relay.entry
    }

    @Synchronized fun retain(ids: Set<Long>) {
        live.keys.filter { it !in ids }.forEach { live.remove(it)?.gateway?.stop() }
        engines.keys.filter { it !in ids }.forEach { engines.remove(it)?.core?.stop() }
    }

    @Synchronized fun clear() = retain(emptySet())

    private companion object { const val USER = "card" }
}
