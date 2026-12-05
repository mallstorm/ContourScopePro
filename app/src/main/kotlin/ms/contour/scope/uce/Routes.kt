package ms.contour.scope.uce

import java.net.InetSocketAddress
import java.net.Proxy

/** Единый контракт выбора маршрута для внутренних инструментов. */
enum class NetworkRoute(val title: String) {
    DIRECT("Напрямую (без прокси приложения)"), SYSTEM_DEFAULT("Как в системе"), UCE_PROXY("Прокси UCE"), UCE_VPN("VPN UCE"), TOR("Tor"), I2P("I2P")
}

enum class Traffic { HTTP, HTTPS, TCP, UDP, MULTICAST, DNS }

data class RouteContext(
    val gatewaySocksPort: Int = 0, val gatewayAuth: Boolean = false, val vpnActive: Boolean = false, val torPort: Int = 0, val i2pPort: Int = 0,
    val gatewayHttpPort: Int = 0,
    val uceVpnSocksPort: Int = 0
)

sealed class RouteDecision {
    /** [proxy] == null — системное поведение приложения. */
    data class Allowed(val proxy: Proxy?, val actual: String) : RouteDecision()
    data class Refused(val reason: String) : RouteDecision()
}

object RouteResolver {
    private fun local(type: Proxy.Type, port: Int) = Proxy(type, InetSocketAddress("127.0.0.1", port))

    /** Неподдерживаемый тип трафика не направляется в транспорт и не уходит молча напрямую. */
    fun resolve(route: NetworkRoute, traffic: Traffic, c: RouteContext): RouteDecision {
        val stream = traffic == Traffic.HTTP || traffic == Traffic.HTTPS || traffic == Traffic.TCP
        return when (route) {
            NetworkRoute.DIRECT -> RouteDecision.Allowed(Proxy.NO_PROXY, if (c.vpnActive) "Без прокси приложения, но через активный системный VPN" else "Напрямую")
            NetworkRoute.SYSTEM_DEFAULT -> RouteDecision.Allowed(null, if (c.vpnActive) "Системный маршрут: активен VPN" else "Системный маршрут")
            NetworkRoute.UCE_PROXY -> when {
                !stream -> RouteDecision.Refused("Прокси UCE передаёт только TCP/HTTP/HTTPS")
                c.gatewaySocksPort == 0 -> RouteDecision.Refused("Локальный шлюз UCE не запущен")
                c.gatewayAuth -> RouteDecision.Refused("Шлюз требует пароль: внутренние инструменты используют его только без авторизации")
                // Веб-запросы идут через HTTP-вход шлюза: имя узла разрешает внешний сервер, а не телефон.
                (traffic == Traffic.HTTP || traffic == Traffic.HTTPS) && c.gatewayHttpPort > 0 ->
                    RouteDecision.Allowed(local(Proxy.Type.HTTP, c.gatewayHttpPort), "Прокси UCE")
                else -> RouteDecision.Allowed(local(Proxy.Type.SOCKS, c.gatewaySocksPort), "Прокси UCE")
            }
            NetworkRoute.UCE_VPN -> when {
                !stream -> RouteDecision.Refused("VPN UCE для инструментов поддерживает только TCP/HTTP/HTTPS")
                c.uceVpnSocksPort !in 1..65535 -> RouteDecision.Refused("Подтверждённый VPN UCE недоступен")
                else -> RouteDecision.Allowed(local(Proxy.Type.SOCKS, c.uceVpnSocksPort), "Через подтверждённый VPN UCE")
            }
            NetworkRoute.TOR -> if (stream && c.torPort > 0) RouteDecision.Allowed(local(Proxy.Type.SOCKS, c.torPort), "Tor") else RouteDecision.Refused("Tor не запущен или тип трафика не поддерживается")
            NetworkRoute.I2P -> if ((traffic == Traffic.HTTP) && c.i2pPort > 0) RouteDecision.Allowed(local(Proxy.Type.HTTP, c.i2pPort), "I2P") else RouteDecision.Refused("I2P-прокси не запущен или поддерживает только HTTP")
        }
    }
}
