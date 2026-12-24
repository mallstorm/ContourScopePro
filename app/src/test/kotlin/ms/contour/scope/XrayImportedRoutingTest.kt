package ms.contour.scope

import android.app.Application
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class XrayImportedRoutingTest {
    private fun outbound(tag: String, protocol: String) = JSONObject().put("tag", tag).put("protocol", protocol)
    private fun rule(tag: String) = JSONObject().put("type", "field").put("domain", JSONArray().put("full:example.test")).put("outboundTag", tag)
    private fun source(rules: JSONArray, inbounds: JSONArray = JSONArray(), balancers: JSONArray = JSONArray()): JSONObject {
        val primary = outbound("primary", "trojan").put("settings", JSONObject().put("servers", JSONArray().put(
            JSONObject().put("address", "primary.example").put("port", 443).put("password", "fixture"))))
        val secondary = JSONObject(primary.toString()).put("tag", "secondary")
        return JSONObject().put("outbounds", JSONArray().put(primary).put(secondary).put(outbound("direct", "freedom")).put(outbound("blocked", "blackhole")))
            .put("inbounds", inbounds).put("routing", JSONObject().put("rules", rules).put("balancers", balancers))
    }
    private fun built(root: JSONObject): List<JSONObject> = JSONObject(XrayConfigBuilder.build(root.toString(), null).json)
        .getJSONObject("routing").getJSONArray("rules").let { rs -> (0 until rs.length()).map(rs::getJSONObject) }
    private fun targeted(rules: List<JSONObject>) = rules.map { it.optString("outboundTag", it.optString("balancerTag")) }

    @Test fun dnsFirstImportedProxyAndBlockBeforeFallback() {
        val rs = built(source(JSONArray().put(rule("blocked")).put(rule("secondary")).put(rule("direct"))))
        assertEquals(listOf(XrayConfigBuilder.DNS_TAG, "primary", "blocked", "secondary", "primary"), targeted(rs).take(5))
        assertTrue(targeted(rs).indexOf("direct") > targeted(rs).lastIndexOf("primary"))
        assertEquals(XrayConfigBuilder.SOCKS_TAG, rs[2].getJSONArray("inboundTag").getString(0))
    }
    @Test fun onlyUnambiguousOldInboundIsMapped() {
        val old = JSONObject().put("tag", "old").put("protocol", "socks")
        val rule = rule("secondary").put("inboundTag", JSONArray().put("old"))
        val single = built(source(JSONArray().put(rule), JSONArray().put(old)))
        assertEquals("secondary", single[2].getString("outboundTag"))
        assertEquals(XrayConfigBuilder.SOCKS_TAG, single[2].getJSONArray("inboundTag").getString(0))
        val two = built(source(JSONArray().put(rule), JSONArray().put(old).put(JSONObject(old.toString()).put("tag", "other"))))
        assertEquals("primary", two[2].getString("outboundTag"))
    }
    @Test fun pureRemoteBalancerWorksButDirectBalancerCannotBypass() {
        val safe = JSONObject().put("tag", "pool").put("selector", JSONArray().put("secondary"))
        val unsafe = JSONObject().put("tag", "mixed").put("selector", JSONArray().put("direct"))
        val pool = rule("secondary").also { it.remove("outboundTag"); it.put("balancerTag", "pool") }
        val mixed = JSONObject(pool.toString()).put("balancerTag", "mixed")
        val rs = built(source(JSONArray().put(pool).put(mixed), balancers = JSONArray().put(safe).put(unsafe)))
        assertEquals(listOf(XrayConfigBuilder.DNS_TAG, "primary", "pool", "primary"), targeted(rs).take(4))
        assertTrue(targeted(rs).indexOf("mixed") > targeted(rs).lastIndexOf("primary"))
    }
    @Test fun dnsPolicyDoesNotBypassTunnel() {
        assertEquals("https://resolver.example/dns-query", XrayDnsPolicy.insideTunnel("https+local://resolver.example/dns-query"))
        assertEquals("tcp://1.1.1.1", XrayDnsPolicy.insideTunnel("tcp+local://1.1.1.1"))
        val raw = source(JSONArray().put(rule("blocked")))
        val result = JSONObject(XrayConfigBuilder.build(raw.toString(), null).json)
        assertEquals(XrayConfigBuilder.RESOLVER_TAG, result.getJSONObject("dns").getString("tag"))
        assertEquals("primary", XrayConfigBuilder.selectedExit(result.getJSONObject("routing").getJSONArray("rules")))
    }
    @Test fun simpleLinkKeepsExistingFallback() {
        val rs = JSONObject(XrayConfigBuilder.build("socks5://127.0.0.1:1080", null).json).getJSONObject("routing").getJSONArray("rules")
        assertEquals(3, rs.length())
        assertEquals(XrayConfigBuilder.PROXY_TAG, rs.getJSONObject(2).getString("outboundTag"))
    }
}
