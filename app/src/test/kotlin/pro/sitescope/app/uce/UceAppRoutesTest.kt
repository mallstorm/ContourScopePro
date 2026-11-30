package pro.sitescope.app.uce

import android.app.Application
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.net.InetAddress

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class UceAppRoutesTest {
    private fun server(link: String) = LinkParser.parse(link, "t", true)!!
    private val ip = InetAddress.getByAddress(byteArrayOf(11, 2, 3, 4))

    private fun twoExits() = listOf(
        AppExit("app-exit-0", AppRouteConfig.outbound(server("socks5://u:p@proxy.example.com:1080"), ip), listOf(10101)),
        AppExit("app-exit-1", AppRouteConfig.outbound(server("vless://11111111-2222-3333-4444-555555555555@vpn.example.com:443?security=tls&sni=vpn.example.com&type=tcp"), null), listOf(10202, 10303)))

    private fun rules(json: String) = JSONObject(json).getJSONObject("routing").getJSONArray("rules").let { a -> (0 until a.length()).map { a.getJSONObject(it) } }

    @Test fun eachAppGoesToItsOwnExitAndTheRestIsBlocked() {
        val rules = rules(AppRouteConfig.build(twoExits()))
        val byUid = rules.filter { it.has("process") }.associate { r -> r.getJSONArray("process").toString() to r.getString("outboundTag") }
        assertEquals(mapOf("[\"10101\"]" to "app-exit-0", "[\"10202\",\"10303\"]" to "app-exit-1"), byUid)
        assertEquals(AppRouteConfig.DNS_OUT, rules.first().getString("outboundTag"))
        val last = rules.last()
        assertEquals(AppRouteConfig.BLOCK, last.getString("outboundTag"))
        assertFalse(last.has("process"))
        assertFalse(last.has("inboundTag"))
    }

    @Test fun dnsUsesDohThroughTheExits() {
        val json = AppRouteConfig.build(twoExits())
        val root = JSONObject(json)
        val dns = root.getJSONObject("dns").getJSONArray("servers")
        for (i in 0 until dns.length()) {
            val entry = dns.getJSONObject(i)
            assertTrue(entry.getString("address").startsWith("https://"))
            assertTrue(rules(json).any { it.optJSONArray("inboundTag")?.optString(0) == entry.getString("tag") && it.getString("outboundTag").startsWith("app-exit-") })
        }
        val inbound = root.getJSONArray("inbounds").getJSONObject(0)
        assertEquals("tun", inbound.getString("protocol"))
        assertFalse("перехват домена ломает определение приложения", inbound.has("sniffing"))
        assertEquals("AsIs", root.getJSONObject("routing").getString("domainStrategy"))
    }

    @Test fun quicIsBlockedBeforeAppRules() {
        val rules = rules(AppRouteConfig.build(twoExits()))
        val quic = rules.indexOfFirst { it.optString("network") == "udp" && it.optString("port") == "443" }
        assertTrue(quic >= 0)
        assertEquals(AppRouteConfig.BLOCK, rules[quic].getString("outboundTag"))
        assertTrue(quic < rules.indexOfFirst { it.has("process") })
    }

    @Test fun dnsStartsWithTheFastestExitAndKeepsStaleAnswers() {
        val exits = twoExits().mapIndexed { i, e -> e.copy(latencyMs = if (i == 0) 1300L else 300L) }
        val dns = JSONObject(AppRouteConfig.build(exits)).getJSONObject("dns")
        assertEquals("app-dns-1", dns.getJSONArray("servers").getJSONObject(0).getString("tag"))
        assertEquals(AppRouteConfig.dnsUrl(1), dns.getJSONArray("servers").getJSONObject(0).getString("address"))
        assertTrue(dns.getBoolean("serveStale"))
        assertEquals(3600, dns.getInt("serveExpiredTTL"))
    }

    @Test fun classicProxiesUseTheCheckedAddress() {
        val socks = AppRouteConfig.outbound(server("socks5://u:p@proxy.example.com:1080"), ip)
        val entry = socks.getJSONObject("settings").getJSONArray("servers").getJSONObject(0)
        assertEquals("socks", socks.getString("protocol"))
        assertEquals("11.2.3.4", entry.getString("address"))
        assertEquals("u", entry.getJSONArray("users").getJSONObject(0).getString("user"))
        val tls = AppRouteConfig.outbound(server("https://proxy.example.com:8443"), ip)
        assertEquals("http", tls.getString("protocol"))
        val settings = tls.getJSONObject("streamSettings").getJSONObject("tlsSettings")
        assertEquals("proxy.example.com", settings.getString("serverName"))
        assertFalse(settings.optBoolean("allowInsecure"))
    }

    @Test fun unsupportedAndConflictingCardsAreRefused() {
        assertFalse(AppRoutes.supported(Protocol.SOCKS4))
        assertFalse(AppRoutes.supported(Protocol.HYSTERIA2))
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.outbound(server("socks4://1.2.3.4:1080"), ip) }
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.build(emptyList()) }
        val outbound = AppRouteConfig.outbound(server("socks5://1.2.3.4:1080"), ip)
        assertThrows(IllegalArgumentException::class.java) {
            AppRouteConfig.build(listOf(AppExit("a", outbound, listOf(10101)), AppExit("b", outbound, listOf(10101))))
        }
    }

    @Test fun selfTestEntriesAreLocalAuthenticatedAndBoundToTheirExit() {
        val json = AppRouteConfig.build(twoExits(), listOf(AppProbe(40001, "probe", "secret-1"), AppProbe(40002, "probe", "secret-2")), "info")
        val inbounds = JSONObject(json).getJSONArray("inbounds")
        assertEquals(3, inbounds.length())
        for (i in 1..2) {
            val inbound = inbounds.getJSONObject(i)
            assertEquals("127.0.0.1", inbound.getString("listen"))
            assertEquals("password", inbound.getJSONObject("settings").getString("auth"))
            assertTrue(rules(json).any { it.optJSONArray("inboundTag")?.optString(0) == inbound.getString("tag") && it.getString("outboundTag") == "app-exit-${i - 1}" })
        }
        assertEquals(AppRouteConfig.BLOCK, rules(json).last().getString("outboundTag"))
    }

    @Test fun reportLinesLoseCredentials() {
        val line = "dial vless://11111111-2222-3333-4444-555555555555@vpn.example.com password=hunter2 socks5://user:pw@1.2.3.4:1080"
        val safe = AppRoutes.redact(line)
        assertFalse(safe.contains("11111111-2222"))
        assertFalse(safe.contains("hunter2"))
        assertFalse(safe.contains("user:pw"))
    }

    private fun record(id: Long, country: String, score: Int, reserve: Boolean = false, status: ServerStatus = ServerStatus.VERIFIED) =
        server("socks5://11.0.0.$id:1080").copy(id = id, country = country, score = score, reserve = reserve, status = status)

    @Test fun replacementKeepsOwnBackupsFirstAndStaysInTheSameCountry() {
        val card = AppRoute("a", "A", 1, reserve = listOf(2))
        val pool = listOf(record(3, "US", 90), record(4, "DE", 99), record(5, "US", 40, reserve = true), record(6, "US", 95, status = ServerStatus.DEAD))
        assertEquals(listOf(2L, 5L, 3L), AppReserve.candidates(card, record(1, "US", 50), pool, setOf(1L)))
        assertEquals(listOf(2L, 5L, 4L, 3L), AppReserve.candidates(card.copy(anyCountry = true), record(1, "US", 50), pool, setOf(1L)))
        assertEquals(listOf(2L), AppReserve.candidates(card.copy(autoReserve = false), record(1, "US", 50), pool, setOf(1L)))
        assertEquals("страна неизвестна: чужую не подставляем", listOf(2L), AppReserve.candidates(card, record(1, "", 50), pool, setOf(1L)))
    }

    @Test fun oneLostCheckDoesNotSwitchTheServer() {
        val watch = FailureWatch()
        assertFalse(watch.report(1, false))
        assertFalse(watch.report(1, true))
        assertFalse(watch.report(1, false))
        assertTrue(watch.report(1, false))
    }

    @Test fun deadExitStaysInsideTheTunnelAndServesNoDns() {
        val exits = listOf(AppExit.blocked("app-exit-0", listOf(10101)), twoExits()[1])
        val json = AppRouteConfig.build(exits)
        val rules = rules(json)
        assertEquals("app-exit-0", rules.first { it.optJSONArray("process")?.optString(0) == "10101" }.getString("outboundTag"))
        assertTrue(rules.filter { it.optJSONArray("inboundTag")?.optString(0)?.startsWith("app-dns-") == true && it.has("outboundTag") && !it.has("port") }
            .all { it.getString("outboundTag") == "app-exit-1" })
        val outbounds = JSONObject(json).getJSONArray("outbounds")
        assertEquals("blackhole", outbounds.getJSONObject(0).getString("protocol"))
        for (i in 0 until outbounds.length()) assertNotEquals("freedom", outbounds.getJSONObject(i).getString("protocol"))
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.build(listOf(AppExit.blocked("x", listOf(1)))) }
    }

    @Test fun backupsSurviveStorageAndOldCardsStillLoad() {
        val card = AppRoute("a", "A", 1, reserve = listOf(2, 3), autoReserve = false, anyCountry = true)
        assertEquals(listOf(card), AppRoutes.decode(AppRoutes.encode(listOf(card))))
        assertEquals(listOf(AppRoute("a", "A", 7)), AppRoutes.decode("""[{"pkg":"a","label":"A","server":7,"enabled":true}]"""))
    }

    @Test fun cardsSurviveStorage() {
        val cards = listOf(AppRoute("org.telegram.messenger", "Telegram", 5), AppRoute("com.google.android.youtube", "YouTube", 7, false))
        assertEquals(cards, AppRoutes.decode(AppRoutes.encode(cards)))
        assertEquals(emptyList<AppRoute>(), AppRoutes.decode("not json"))
    }
}
