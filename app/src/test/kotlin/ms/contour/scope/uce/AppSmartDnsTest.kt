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

    @Test fun knownAppsUseExactPackagePresetsAndKeepOtherRoutes() {
        val apps = listOf("com.openai.chatgpt", "com.anthropic.claude", "com.openai.chatgpt")
        assertEquals((AppSmartDns.chatGpt + AppSmartDns.claude).distinct().sorted(), AppSmartDns.suggestedDomains(apps))
        assertTrue(AppSmartDns.suggestedDomains(listOf("fake.com.openai.chatgpt", "com.android.chrome")).isEmpty())
        assertTrue(AppSmartDns.initialAutomatic(null, apps))
        assertTrue(AppSmartDns.initialAutomatic(AppSmartDns("geodema"), apps))
        assertFalse(AppSmartDns.initialAutomatic(policy, apps))
        assertFalse(AppSmartDns.initialAutomatic(AppSmartDns("geodema", automaticDomains = false), apps))
        assertFalse(AppSmartDns.initialAutomatic(null, listOf("unknown")))
        val autodns = AppSmartDns("geodema", automaticDomains = true).forPackages(listOf(card.pkg))
        val configured = card.copy(smartDns = autodns)
        assertNull(AppSmartDns.conflict(listOf(configured, AppRoute("other", "Other", 1))))
        assertEquals(configured, AppRoutes.decode(AppRoutes.encode(listOf(configured))).single())
        assertEquals(AppSmartDns.chatGpt.sorted(), autodns.domains)
        assertNotNull(AppSmartDns.conflict(listOf(configured.copy(smartDns = autodns.forPackages(listOf("unknown"))))))
    }

    @Test fun automaticScopeFollowsAppChangesButManualScopeIsPreserved() {
        val auto = card.copy(smartDns = policy.copy(automaticDomains = true).forPackages(card.packages))
        val group = AppRoutes.addApps(listOf(auto), auto.id, listOf(AppRef("com.anthropic.claude", "Claude"))).single()
        assertEquals((AppSmartDns.chatGpt + AppSmartDns.claude).distinct().sorted(), group.smartDns!!.domains)
        val split = AppRoutes.splitApp(listOf(group), group.id, "com.anthropic.claude")
        assertEquals(AppSmartDns.chatGpt.sorted(), split[0].smartDns!!.domains)
        assertEquals(AppSmartDns.claude.sorted(), split[1].smartDns!!.domains)
        val manual = card.copy(smartDns = policy.copy(automaticDomains = false))
        val edited = AppRoutes.addApps(listOf(manual), manual.id, listOf(AppRef("com.anthropic.claude", "Claude"))).single()
        assertEquals(manual.smartDns, edited.smartDns)
        assertEquals(edited, AppRoutes.decode(AppRoutes.encode(listOf(edited))).single())
    }

    @Test fun refusesConflictingSharedDnsPolicies() {
        assertNull(AppSmartDns.conflict(listOf(card)))
        assertNull(AppSmartDns.conflict(listOf(card, AppRoute("other", "Other", 1))))
        assertNotNull(AppSmartDns.conflict(listOf(card.copy(smartDns = policy.copy(domains = emptyList())), AppRoute("other", "Other", 1))))
        val second = card.copy(pkg = "other", smartDns = policy.copy(domains = listOf("claude.ai")))
        assertEquals(listOf("chatgpt.com", "claude.ai", "openai.com"), AppSmartDns.activePolicies(listOf(card, second)).single().domains)
        assertNull(AppSmartDns.conflict(listOf(card, AppRoute("other", "Other", 1, enabled = false))))
        assertNotNull(AppSmartDns.conflict(listOf(card, card.copy(pkg = "other", smartDns = policy.copy(providerId = "malw-link")))))
        assertNotNull(AppSmartDns.conflict(listOf(card.copy(decrypt = true))))
        assertNull(AppSmartDns.parse("comss-one", ""))
    }

    @Test fun matchingDomainsHaveNoFallbackAndDoNotUseCustomHosts() {
        val smart = AppSmartDnsRuntime(endpoint, policy)
        val options = AppRouteOptions(
            hosts = mapOf("api.openai.com" to listOf("1.2.3.4"), "openai.com.example" to listOf("2.3.4.5")),
            smartDns = listOf(smart))
        val exit = AppExit("direct", AppExit.directOutbound(), listOf(10000), smartDns = true)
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

    @Test fun smartDnsAndV2rayHaveSeparateExitsAndDefaultDnsStillUsesProxy() {
        val smart = AppExit("smart", AppExit.directOutbound(), listOf(10000), smartDns = true)
        val link = "vless://11111111-2222-3333-4444-555555555555@vpn.example.com:443?security=tls&sni=vpn.example.com&type=tcp"
        val provider = LinkParser.parse(link, "test", true)!!
        val proxy = AppExit("proxy", AppRouteConfig.outbound(provider, null), listOf(10001))
        val opts = AppRouteOptions(smartDns = listOf(AppSmartDnsRuntime(endpoint, policy)))
        val plan = AppRouteConfig.plan(listOf(proxy, smart), options = opts)
        val arr = plan.routing.getJSONArray("rules")
        val rules = (0 until arr.length()).map(arr::getJSONObject)
        fun inbound(rule: JSONObject) = rule.optJSONArray("inboundTag")?.optString(0)
        val dnsExit = rules.single { inbound(it) == "app-smart-dns" }.getString("outboundTag")
        assertEquals("freedom", plan.outbounds.getValue(dnsExit).getString("protocol"))
        val normalExit = rules.single { inbound(it) == "app-dns-0" }.getString("outboundTag")
        assertEquals("vless", plan.outbounds.getValue(normalExit).getString("protocol"))
        assertTrue(rules.any { it.optJSONArray("process")?.optString(0) == "10000" && it.optString("outboundTag") == "smart" })
        assertTrue(rules.any { it.optJSONArray("process")?.optString(0) == "10001" && it.optString("outboundTag") == "proxy" })
    }

    @Test fun separateProvidersUseDisjointDomainsAndDoNotLeakFallback() {
        val claude = AppSmartDns("geodema", listOf("claude.ai", "anthropic.com"))
        val c = AppRoute("com.anthropic.claude", "Claude", smartDns = claude)
        val proxy = AppRoute("other", "Other", 19)
        assertNull(AppSmartDns.conflict(listOf(card, c, proxy)))
        val policies = AppSmartDns.activePolicies(listOf(card, c, proxy))
        assertEquals(listOf("dns-ai", "geodema"), policies.map { it.providerId })
        assertEquals(listOf("chatgpt.com", "openai.com"), policies[0].domains)
        assertEquals(listOf("anthropic.com", "claude.ai"), policies[1].domains)
        val overlap = c.copy(smartDns = claude.copy(domains = listOf("api.openai.com")))
        assertTrue(AppSmartDns.conflict(listOf(card, overlap))!!.contains("пересекаются"))
        assertNotNull(AppSmartDns.conflict(listOf(card, c.copy(smartDns = claude.copy(domains = emptyList())))))
        assertNull(AppSmartDns.conflict(listOf(card, overlap.copy(enabled = false))))
        val runtimes = listOf(AppSmartDnsRuntime(endpoint, policies[0]),
            AppSmartDnsRuntime("https://dns.geodema.love/dns-query", policies[1]))
        val opts = AppRouteOptions(smartDns = runtimes, hosts = mapOf(
            "api.openai.com" to listOf("1.2.3.4"), "api.anthropic.com" to listOf("1.2.3.5"), "other.example" to listOf("1.2.3.6")))
        val direct = listOf(AppExit("chatgpt", AppExit.directOutbound(), listOf(10000), smartDns = true),
            AppExit("claude", AppExit.directOutbound(), listOf(10001), smartDns = true))
        val json = JSONObject(AppRouteConfig.build(direct, options = opts))
        val dns = json.getJSONObject("dns")
        assertTrue(dns.getBoolean("disableFallbackIfMatch"))
        assertFalse(dns.getBoolean("serveStale"))
        val servers = dns.getJSONArray("servers")
        assertEquals(6, servers.length())
        assertEquals(endpoint, servers.getJSONObject(0).getString("address"))
        assertEquals("domain:chatgpt.com", servers.getJSONObject(0).getJSONArray("domains").getString(0))
        assertEquals("https://dns.geodema.love/dns-query", servers.getJSONObject(1).getString("address"))
        assertEquals("domain:anthropic.com", servers.getJSONObject(1).getJSONArray("domains").getString(0))
        assertTrue(servers.getJSONObject(0).getBoolean("skipFallback"))
        assertTrue(servers.getJSONObject(1).getBoolean("skipFallback"))
        assertFalse(dns.getJSONObject("hosts").has("api.openai.com"))
        assertFalse(dns.getJSONObject("hosts").has("api.anthropic.com"))
        assertTrue(dns.getJSONObject("hosts").has("other.example"))
        val rule = json.getJSONObject("routing").getJSONArray("rules").getJSONObject(0)
        assertEquals("app-smart-dns-direct", rule.getString("outboundTag"))
        assertEquals("app-smart-dns", rule.getJSONArray("inboundTag").getString(0))
        assertEquals(1, rule.getJSONArray("inboundTag").length())
        val second = json.getJSONObject("routing").getJSONArray("rules").getJSONObject(1)
        assertEquals("app-smart-dns-1", second.getJSONArray("inboundTag").getString(0))
        assertEquals("app-smart-dns-direct-1", second.getString("outboundTag"))
    }

    @Test fun fullDnsScopeHasJustOneResolver() {
        val smart = AppSmartDnsRuntime(endpoint, policy.copy(domains = emptyList()))
        val dns = JSONObject(AppRouteConfig.base(AppRouteOptions(smartDns = listOf(smart)))).getJSONObject("dns")
        assertEquals(1, dns.getJSONArray("servers").length())
        assertEquals(endpoint, dns.getJSONArray("servers").getJSONObject(0).getString("address"))
    }
}
