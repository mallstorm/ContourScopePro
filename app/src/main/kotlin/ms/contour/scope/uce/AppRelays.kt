package ms.contour.scope.uce

import java.util.UUID

/**
 * Локальные посредники карточек приложений: Xray не подключается к SOCKS4 и SOCKS4a сам, поэтому идёт к ним
 * через вход SOCKS5 на 127.0.0.1 со случайным паролем. Один посредник на сервер; пока сервер нужен, порт и
 * пароль не меняются, иначе пересоздавался бы выход и обрывались соединения. Только TCP.
 */
class AppRelays {
    private class Relay(val gateway: LocalGateway, val entry: AppProbe)
    private val live = HashMap<Long, Relay>()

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
    }

    @Synchronized fun clear() = retain(emptySet())

    private companion object { const val USER = "card" }
}
