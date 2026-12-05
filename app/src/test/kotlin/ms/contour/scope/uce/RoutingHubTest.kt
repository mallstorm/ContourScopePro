package ms.contour.scope.uce

import ms.contour.scope.ui.ToolRegistry
import org.junit.Assert.*
import org.junit.Test

@org.junit.runner.RunWith(org.robolectric.RobolectricTestRunner::class)
@org.robolectric.annotation.Config(sdk = [28], application = android.app.Application::class)
class RoutingHubTest {
    @Test fun obsoleteNavigationOpensCardsAndNormalRoutingTabsStillWork() {
        assertEquals(RoutingTab.APPS, routingStart(1))
        assertEquals(RoutingTab.APPS, routingStart(8))
        assertEquals(RoutingTab.APPS, routingStart(9))
        assertEquals(RoutingTab.SCANNER, routingStart(RoutingTab.SCANNER))
        assertEquals(RoutingTab.SERVERS, routingStart(RoutingTab.SERVERS))
    }

    @Test fun transferCreatesNoTunnelAndDoesNotReplaceExistingRoutes() {
        val legacy = RetiredProfile(setOf("one"), false, listOf(11L, 12L), 2, 15,
            listOf("direct.example"), emptyList(), listOf("blocked.example", "192.0.2.9"), emptyList())
        val created = legacy.copyInto(AppRoute("one", "One", enabled = false))
        assertEquals(listOf(11L, 12L), created.chain())
        assertEquals(15, created.rotateMinutes)
        assertEquals(AppRoutes.DIRECT, created.siteServer)
        assertEquals(listOf("direct.example"), created.sites)
        assertEquals(listOf("blocked.example", "192.0.2.9"), created.blocked)
        assertFalse(created.enabled)
        assertEquals(created, AppRoutes.decode(AppRoutes.encode(listOf(created))).single())

        val existing = AppRoute("one", "One", serverId = 90, sites = listOf("existing.example"), siteServer = 21)
        val after = legacy.copyInto(existing)
        assertEquals(existing.serverId, after.serverId)
        assertEquals(existing.sites, after.sites)
        assertEquals(existing.siteServer, after.siteServer)
    }

    @Test fun toolCatalogHasNoSecondVpnOrTlsEntry() {
        val routes = ToolRegistry.groups.flatMap { it.tools }.map { it.route }
        assertEquals(1, routes.count { it == "keys" })
        assertFalse(routes.any { it in setOf("vpn", "tls-inspector", "https-content") })
    }
}
