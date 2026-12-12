package ms.contour.scope.uce

import android.app.Application
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class AppSmartDnsTest {
    private val policy = AppSmartDns("dns-ai", listOf("chatgpt.com", "openai.com"))
    private val endpoint = "https://dns.dns-ai.ru/dns-query"
    private val card = AppRoute("com.openai.chatgpt", "ChatGPT", serverId = 17, smartDns = policy)

    @Test fun roundTripsWithoutConvertingSavedProxyIntoDirect() {
        val loaded = AppRoutes.decode(AppRoutes.encode(listOf(card))).single()
        assertEquals(card, loaded)
        assertTrue(loaded.assigned)
        assertEquals(AppRoutes.DIRECT, loaded.effectiveServerId)
        assertEquals(17L, loaded.copy(smartDns = null).effectiveServerId)
    }

    @Test fun refusesConflictingSharedDnsPolicies() {
        assertNull(AppSmartDns.conflict(listOf(card)))
        assertNotNull(AppSmartDns.conflict(listOf(card, AppRoute("other", "Other", 1))))
        assertNull(AppSmartDns.conflict(listOf(card, AppRoute("other", "Other", 1, enabled = false))))
        assertNotNull(AppSmartDns.conflict(listOf(card, card.copy(pkg = "other", smartDns = policy.copy(providerId = "malw-link")))))
        assertNotNull(AppSmartDns.conflict(listOf(card.copy(decrypt = true))))
        assertNull(AppSmartDns.parse("comss-one", ""))
    }

    @Test fun matchingDomainsHaveNoFallbackAndDoNotUseCustomHosts() {
        val smart = AppSmartDnsRuntime(endpoint, policy)
        val options = AppRouteOptions(
            hosts = mapOf("api.openai.com" to listOf("1.2.3.4"), "openai.com.example" to listOf("2.3.4.5")),
            smartDns = smart)
        val exit = AppExit("direct", AppExit.directOutbound(), listOf(10000))
        val root = JSONObject(AppRouteConfig.build(listOf(exit), options = options))
        val dns = root.getJSONObject("dns")
        assertTrue(dns.getBoolean("disableFallbackIfMatch"))
        assertFalse(dns.getBoolean("serveStale"))
        assertFalse(dns.getJSONObject("hosts").has("api.openai.com"))
        assertTrue(dns.getJSONObject("hosts").has("openai.com.example"))
        val servers = dns.getJSONArray("servers")
        assertEquals(5, servers.length())
        assertEquals(endpoint, servers.getJSONObject(0).getString("address"))
        assertEquals("domain:chatgpt.com", servers.getJSONObject(0).getJSONArray("domains").getString(0))
        assertTrue(servers.getJSONObject(0).getBoolean("skipFallback"))
        val rules = root.getJSONObject("routing").getJSONArray("rules")
        assertEquals("app-smart-dns-direct", rules.getJSONObject(0).getString("outboundTag"))
        assertEquals("853", rules.getJSONObject(1).getString("port"))
        assertEquals(AppRouteConfig.BLOCK, rules.getJSONObject(1).getString("outboundTag"))
        assertEquals(AppRouteConfig.DNS_OUT, rules.getJSONObject(2).getString("outboundTag"))
    }

    @Test fun fullDnsScopeHasJustOneResolver() {
        val smart = AppSmartDnsRuntime(endpoint, policy.copy(domains = emptyList()))
        val dns = JSONObject(AppRouteConfig.base(AppRouteOptions(smartDns = smart))).getJSONObject("dns")
        assertEquals(1, dns.getJSONArray("servers").length())
        assertEquals(endpoint, dns.getJSONArray("servers").getJSONObject(0).getString("address"))
    }
}
