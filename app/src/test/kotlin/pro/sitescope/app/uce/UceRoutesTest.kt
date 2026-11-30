package pro.sitescope.app.uce

import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.*
import org.junit.Test
import java.io.IOException
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.ServerSocket
import java.net.URL

class UceRoutesTest {
    @After fun reset() = ToolRoutes.configure(emptyMap(), { RouteContext() })

    @Test fun defaultRouteDoesNotAskEnvironment() {
        ToolRoutes.configure(emptyMap(), { error("окружение не должно опрашиваться") })
        assertEquals("Системный маршрут", ToolRoutes.describe(RoutedArea.SITE))
        ToolRoutes.open(RoutedArea.SITE, URL("https://example.invalid/"))
    }

    @Test fun unavailableRouteFailsInsteadOfGoingDirect() {
        for (route in listOf(NetworkRoute.UCE_PROXY, NetworkRoute.UCE_VPN, NetworkRoute.TOR, NetworkRoute.I2P)) {
            ToolRoutes.configure(mapOf(RoutedArea.SITE to route), { RouteContext() })
            assertThrows(route.name, IOException::class.java) { ToolRoutes.open(RoutedArea.SITE, URL("http://example.invalid/")) }
            assertTrue(ToolRoutes.describe(RoutedArea.SITE).startsWith("Недоступен"))
        }
        // Выбор для одной группы не меняет остальные.
        assertEquals(NetworkRoute.SYSTEM_DEFAULT, ToolRoutes.route(RoutedArea.TV))
    }

    @Test fun toolRequestsReallyUseGatewayHttpPort() {
        FakeWeb { path, _ -> 200 to path }.start().use { proxy ->
            ToolRoutes.configure(mapOf(RoutedArea.IP to NetworkRoute.UCE_PROXY), { RouteContext(gatewaySocksPort = 1, gatewayHttpPort = proxy.port) })
            val c = ToolRoutes.open(RoutedArea.IP, URL("http://example.invalid/data")) as HttpURLConnection
            assertEquals("http://example.invalid/data", c.inputStream.bufferedReader().readText())
        }
    }

    @Test fun tcpCheckFollowsRouteAndRefusesWithoutIt() {
        FakeWeb().start().use { web -> FakeProxy(FakeProxy.Kind.SOCKS5).start().use { proxy ->
            ToolRoutes.configure(mapOf(RoutedArea.CHECKS to NetworkRoute.UCE_PROXY), { RouteContext(gatewaySocksPort = proxy.port) })
            ToolRoutes.connect(RoutedArea.CHECKS, "service.example", web.port, 3000).use { assertTrue(it.isConnected) }
            assertEquals(1, proxy.requested.size)
            ToolRoutes.configure(mapOf(RoutedArea.CHECKS to NetworkRoute.TOR), { RouteContext() })
            assertThrows(IOException::class.java) { ToolRoutes.connect(RoutedArea.CHECKS, "service.example", web.port, 3000) }
            // Узел своей сети проверяется напрямую при любом маршруте.
            ToolRoutes.connect(RoutedArea.CHECKS, "127.0.0.1", web.port, 3000).use { assertTrue(it.isConnected) }
        } }
    }

    @Test fun vpnRelayCarriesSocks4AndRequiresPassword() {
        FakeWeb { _, _ -> 200 to "via-relay" }.start().use { web -> FakeProxy(FakeProxy.Kind.SOCKS4).start().use { outer ->
            val relay = VpnRelay(0, "uce", "relay-password-123456")
            try {
                val link = relay.start(Upstream(Protocol.SOCKS4A, "127.0.0.1", outer.port))
                assertTrue(link.startsWith("socks5://uce:relay-password-123456@127.0.0.1:"))
                val local = Upstream.fromLink(link)
                assertEquals("via-relay", ProxyClient.fetch(local, "http://site.example:${web.port}/", 3000).body)
                assertEquals(1, outer.requested.size)
                assertThrows(IOException::class.java) { ProxyClient.fetch(local.copy(password = "wrong-password"), "http://site.example:${web.port}/", 3000) }
                assertThrows(IOException::class.java) { ProxyClient.fetch(local.copy(user = "", password = ""), "http://site.example:${web.port}/", 3000) }
            } finally { relay.stop() }
        } }
    }

    @Test fun dnsQueueRejectsBeforeTcp() = runBlocking {
        val validator = ProxyValidator(TargetManager(), { 2000 }, { "" }, resolver = { throw java.net.UnknownHostException(it) })
        val refused = validator.resolve(LinkParser.parse("http://missing.example:8080", "t", true)!!)
        assertEquals(Outcome.FAILURE, refused!!.outcome)
        assertTrue(refused.reason.startsWith("DNS"))
    }

    @Test fun selectionIsSaved() {
        val saved = ArrayList<Pair<RoutedArea, NetworkRoute>>()
        ToolRoutes.configure(emptyMap(), { RouteContext() }) { a, r -> saved += a to r }
        ToolRoutes.select(RoutedArea.SPEED, NetworkRoute.DIRECT)
        assertEquals(listOf(RoutedArea.SPEED to NetworkRoute.DIRECT), saved)
        assertEquals(NetworkRoute.DIRECT, ToolRoutes.route(RoutedArea.SPEED))
    }

    @Test fun precheckRejectsOnlyClosedPorts() = runBlocking {
        val validator = ProxyValidator(TargetManager(), { 2000 }, { "" })
        val open = ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))
        val record = server(1).copy(host = "127.0.0.1", port = open.localPort, userProvided = true)
        assertNull(validator.precheck(record))
        // Публичный источник не может направить проверку внутрь устройства.
        assertEquals(Outcome.FAILURE, validator.precheck(record.copy(userProvided = false))!!.outcome)
        open.close()
        assertEquals("TCP-порт недоступен", validator.precheck(record)!!.reason)
    }

    @Test fun governorWatchesSocketsAndCpu() {
        val calm = ResourceSample(512L * 1024 * 1024, 90, false, 0, true, openFiles = 100, cpuLoad = 0.2)
        assertEquals(1.0, ResourceGovernor.factor(calm), 0.0)
        assertEquals(0.5, ResourceGovernor.factor(calm.copy(openFiles = 700)), 0.0)
        assertEquals(0.25, ResourceGovernor.factor(calm.copy(openFiles = 950)), 0.0)
        assertEquals(0.5, ResourceGovernor.factor(calm.copy(cpuLoad = 0.9)), 0.0)
    }

    @Test fun performanceModesFollowSpecification() {
        val expected = mapOf(Performance.GENTLE to listOf(2, 16, 8, 2, 1), Performance.BALANCED to listOf(4, 32, 24, 4, 2), Performance.MAXIMUM to listOf(6, 64, 48, 8, 4))
        for ((mode, values) in expected) ScanLimits.of(mode).let { assertEquals(values, listOf(it.fetch, it.tcp, it.proxy, it.xray, it.singbox)) }
    }

    @Test fun certificateCheckSkippedOnlyWhenKeyAllowsInsecure() {
        val checker = pro.sitescope.app.keys.KeyChecker
        assertTrue(checker.allowsInsecure("trojan://p@h:443?allowInsecure=1"))
        assertTrue(checker.allowsInsecure("hysteria2://p@h:443?insecure=true"))
        assertFalse(checker.allowsInsecure("vless://u@h:443?security=tls&allowInsecure=0"))
        assertFalse(checker.allowsInsecure("vless://u@h:443?security=tls"))
    }
}
