package ms.contour.scope.uce

import ms.contour.scope.ui.ToolRegistry
import ms.contour.scope.vpn.session.VpnFamily
import org.junit.Assert.*
import org.junit.Test

class RoutingHubTest {
    @Test fun activeOwnerDeterminesWhichStartStopPanelIsVisible() {
        assertFalse(deviceRoutingProfile(requested = true, owner = VpnFamily.APP_ROUTES))
        assertTrue(deviceRoutingProfile(requested = false, owner = VpnFamily.HOSTS))
    }

    @Test fun cardsAreDefaultAndDeviceProfileRemainsExplicit() {
        assertFalse(deviceRoutingProfile(requested = false, owner = null))
        assertTrue(deviceRoutingProfile(requested = true, owner = null))
    }

    @Test fun toolCatalogHasNoSecondVpnOrTlsEntry() {
        val routes = ToolRegistry.groups.flatMap { it.tools }.map { it.route }
        assertEquals(1, routes.count { it == "keys" })
        assertFalse(routes.any { it in setOf("vpn", "tls-inspector", "https-content") })
    }
}
