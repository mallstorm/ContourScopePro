package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.dpi.DpiStore
import ms.contour.scope.dpi.DpiAutostart

/** Wait only for a configured local DPI endpoint, before testing the card's server. */
internal object AppDpiStartup {
    fun awaitIfNeeded(context: Context, engine: UceEngine, cards: List<AppRoute>, automatic: Boolean = false): String? {
        val dpi = DpiStore.load(context)
        val port = DpiStore.preferredProxyPort(context, dpi.port)
        val usesDpi = !dpi.isVpn && dpi.autostart && cards.any { card ->
            engine.server(card.effectiveServerId)?.let { server ->
                server.userProvided && server.protocol == Protocol.SOCKS5 &&
                    server.host == "127.0.0.1" && server.port == port
            } == true
        }
        return if (usesDpi && !DpiAutostart.awaitProxy(context, port, timeoutMs = if (automatic) 9000L else 1000L))
            "Локальный DPI не готов на порту $port; остальные карточки продолжают запуск" else null
    }
}
