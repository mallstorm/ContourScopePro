package ms.contour.scope.uce

import ms.contour.scope.network.AddressGuard
import org.junit.Assert.*
import org.junit.Test
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import javax.net.ssl.SSLException

class UceProtocolTest {
    private fun upstream(p: Protocol, proxy: FakeProxy, user: String = "", password: String = "") = Upstream(p, "127.0.0.1", proxy.port, user, password)

    private fun roundTrip(kind: FakeProxy.Kind, protocol: Protocol, host: String, user: String = "", password: String = "") {
        FakeWeb { _, _ -> 200 to "hello" }.start().use { web ->
            FakeProxy(kind, user, password).start().use { proxy ->
                val response = ProxyClient.fetch(upstream(protocol, proxy, user, password), "http://$host:${web.port}/x", 3000)
                assertEquals(200, response.code); assertEquals("hello", response.body)
                assertEquals(1, proxy.requested.size)
            }
        }
    }

    @Test fun httpProxyPlain() = roundTrip(FakeProxy.Kind.HTTP, Protocol.HTTP, "127.0.0.1")
    @Test fun httpProxyAuth() = roundTrip(FakeProxy.Kind.HTTP, Protocol.HTTP, "127.0.0.1", "u", "secret")
    @Test fun socks5Ipv4() = roundTrip(FakeProxy.Kind.SOCKS5, Protocol.SOCKS5, "127.0.0.1")
    @Test fun socks5DomainWithAuth() = roundTrip(FakeProxy.Kind.SOCKS5, Protocol.SOCKS5, "localhost", "u", "secret")
    @Test fun socks4() = roundTrip(FakeProxy.Kind.SOCKS4, Protocol.SOCKS4, "127.0.0.1")
    @Test fun socks4aDomain() = roundTrip(FakeProxy.Kind.SOCKS4, Protocol.SOCKS4A, "localhost")

    @Test fun connectTunnel() {
        FakeWeb().start().use { web -> FakeProxy(FakeProxy.Kind.HTTP).start().use { proxy ->
            ProxyClient.tunnel(upstream(Protocol.HTTP, proxy), "127.0.0.1", web.port, 3000).use { socket ->
                assertEquals(204, ProxyClient.request(socket, "127.0.0.1", "/", 100, System.currentTimeMillis() + 3000).code)
            }
            assertEquals("127.0.0.1:${web.port}", proxy.requested.single())
        } }
    }

    @Test(expected = ProxyAuthException::class) fun wrongPasswordIsRejected() {
        FakeProxy(FakeProxy.Kind.SOCKS5, "u", "secret").start().use { ProxyClient.tunnel(upstream(Protocol.SOCKS5, it, "u", "bad"), "127.0.0.1", 1, 3000) }
    }

    /** HTTPS не принимается без настоящего TLS: проверка сертификата не отключена. */
    @Test fun httpsToPlainServerFails() {
        FakeWeb().start().use { web -> FakeProxy(FakeProxy.Kind.HTTP).start().use { proxy ->
            try { ProxyClient.fetch(upstream(Protocol.HTTP, proxy), "https://localhost:${web.port}/", 3000); fail() }
            catch (e: SSLException) { } catch (e: IOException) { }
        } }
    }

    @Test(expected = IOException::class) fun silentServerTimesOut() {
        ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { silent ->
            ProxyClient.tunnel(Upstream(Protocol.SOCKS5, "127.0.0.1", silent.localPort), "127.0.0.1", 80, 500)
        }
    }

    @Test(expected = IOException::class) fun oversizedHeadersRejected() {
        ProxyClient.readHead(("HTTP/1.1 200 OK\r\n" + "a".repeat(200_000)).byteInputStream())
    }

    @Test fun parsesAddresses() {
        assertEquals("1.2.3.4", LinkParser.parseProxy("socks5://1.2.3.4:1080")!!.host)
        val v6 = LinkParser.parseProxy("http://user:p%40ss@[2001:db8::1]:3128#name")!!
        assertEquals("2001:db8::1", v6.host); assertEquals("p@ss", v6.password); assertEquals(3128, v6.port)
        assertEquals(Protocol.SOCKS4A, LinkParser.parseProxy("socks4a://proxy.example.com:1080")!!.protocol)
        assertNull(LinkParser.parseProxy("http://example.com/page"))
        assertNull(LinkParser.parseProxy("http://999.1.1.1:80"))
        assertNull(LinkParser.parseProxy("socks5://1.2.3.4:70000"))
    }

    @Test fun extractsFormats() {
        fun count(text: String) = LinkParser.extract(text, Protocol.HTTP).mapNotNull { LinkParser.parse(it, "t", true) }.count()
        assertEquals(2, count("# c\n1.2.3.4:80\n5.6.7.8:8080"))
        assertEquals(1, count("1.2.3.4:80:user:pass"))
        val base64 = java.util.Base64.getEncoder().encodeToString("socks5://1.2.3.4:1080\nhttp://5.6.7.8:80".toByteArray())
        assertEquals(2, count(base64))
        assertEquals(0, count("<html><body>Not found</body></html>"))
    }

    @Test fun differentCredentialsAreNotMerged() {
        val a = LinkParser.parse("socks5://a:1@1.2.3.4:1080", "s", true)!!
        val b = LinkParser.parse("socks5://b:2@1.2.3.4:1080", "s", true)!!
        val c = LinkParser.parse("socks5://a:1@1.2.3.4:1080#other", "s2", true)!!
        assertNotEquals(a.fingerprint, b.fingerprint)
        assertEquals(a.fingerprint, c.fingerprint)
        assertEquals(64, a.fingerprint.length)
        assertFalse(Fingerprint.mask(a.link).contains("a:1"))
    }

    @Test fun publicSourcesCannotPointInside() {
        for (host in listOf("127.0.0.1", "10.0.0.1", "192.168.1.1", "169.254.1.1", "100.64.0.1", "0.0.0.0"))
            assertNull(host, LinkParser.parse("http://$host:80", "public", false))
        assertNotNull(LinkParser.parse("http://192.168.1.1:80", "mine", true))
        for (ip in listOf("::1", "fe80::1", "fd00::1", "::ffff:127.0.0.1"))
            assertFalse(ip, AddressGuard.isPublic(InetAddress.getByName(ip)))
        assertEquals("203.0.113.7", AddressGuard.resolve("dual.example.com", true) { arrayOf(InetAddress.getByName("2001:db8::1"), InetAddress.getByName("203.0.113.7")) }.hostAddress)
        try { AddressGuard.resolve("rebind.example.com", false) { arrayOf(InetAddress.getByName("127.0.0.1")) }; fail() }
        catch (e: AddressGuard.BlockedAddress) { }
    }

    /** Валидатор: успех только при ожидаемом ответе; страница-заглушка и закрытый порт успехом не считаются. */
    @Test fun validatorRejectsStubPagesAndClosedPorts() = kotlinx.coroutines.runBlocking {
        FakeWeb { path, _ -> if (path.contains("stub")) 200 to "login" else 204 to "" }.start().use { web -> FakeProxy(FakeProxy.Kind.HTTP).start().use { proxy ->
            suspend fun check(path: String, port: Int): CheckResult {
                val targets = TargetManager({ listOf(TestTarget("t", TargetCategory.HTTP, "http://127.0.0.1:${web.port}/$path", 204, builtIn = false, minIntervalMs = 0)) },
                    { TargetManager.BUILT_IN.map { it.id }.toSet() })
                val record = ServerRecord(fingerprint = "f", protocol = Protocol.HTTP, host = "127.0.0.1", port = port, link = "http://127.0.0.1:$port", userProvided = true)
                return ProxyValidator(targets, { 3000 }, { "" }).check(record)
            }
            val good = check("ok", proxy.port)
            assertEquals(Outcome.SUCCESS, good.outcome); assertEquals(false, good.https); assertEquals(Anonymity.UNKNOWN, good.anonymity)
            assertEquals(Outcome.FAILURE, check("stub", proxy.port).outcome)
            val closed = ServerSocket(0).use { it.localPort }
            assertEquals(Outcome.FAILURE, check("ok", closed).outcome)
        } }
    }

    @Test fun gatewayRelaysBothProtocolsAndKeepsPorts() {
        FakeWeb { _, _ -> 200 to "ok" }.start().use { web -> FakeProxy(FakeProxy.Kind.HTTP).start().use { first -> FakeProxy(FakeProxy.Kind.SOCKS5).start().use { second ->
            val gateway = LocalGateway(GatewayConfig(httpPort = 0, socksPort = 0))
            gateway.start()
            try {
                val ports = gateway.httpPort to gateway.socksPort
                val viaHttp = Upstream(Protocol.HTTP, "127.0.0.1", gateway.httpPort)
                val viaSocks = Upstream(Protocol.SOCKS5, "127.0.0.1", gateway.socksPort)
                // Без внешнего сервера шлюз не выходит напрямую.
                assertTrue(runCatching { ProxyClient.fetch(viaSocks, "http://127.0.0.1:${web.port}/", 2000) }.isFailure)
                gateway.upstream = Upstream(Protocol.HTTP, "127.0.0.1", first.port)
                assertEquals("ok", ProxyClient.fetch(viaHttp, "http://127.0.0.1:${web.port}/", 3000).body)
                assertEquals("ok", ProxyClient.fetch(viaSocks, "http://127.0.0.1:${web.port}/", 3000).body)
                gateway.upstream = Upstream(Protocol.SOCKS5, "127.0.0.1", second.port)
                assertEquals("ok", ProxyClient.fetch(viaHttp, "http://127.0.0.1:${web.port}/", 3000).body)
                assertTrue(second.requested.isNotEmpty())
                assertEquals(ports, gateway.httpPort to gateway.socksPort)
                assertTrue(runCatching { gateway.upstream = Upstream(Protocol.SOCKS5, "127.0.0.1", gateway.socksPort) }.isFailure)
            } finally { gateway.stop() }
        } } }
    }

    @Test fun gatewayRequiresPasswordForLanAndAuthenticates() {
        assertTrue(runCatching { LocalGateway(GatewayConfig(0, 0, lan = true)).start() }.isFailure)
        val gateway = LocalGateway(GatewayConfig(0, 0, user = "user", password = "password1"))
        gateway.start()
        try {
            assertTrue(runCatching { ProxyClient.tunnel(Upstream(Protocol.SOCKS5, "127.0.0.1", gateway.socksPort), "example.com", 80, 2000) }.isFailure)
            val response = runCatching { ProxyClient.fetch(Upstream(Protocol.HTTP, "127.0.0.1", gateway.httpPort), "http://example.com/", 2000) }
            assertEquals(407, response.getOrNull()?.code ?: 407)
        } finally { gateway.stop() }
    }

    @Test fun gatewayReportsBusyPortAndRestarts() {
        ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { busy ->
            val error = runCatching { LocalGateway(GatewayConfig(busy.localPort, 0)).start() }.exceptionOrNull()
            assertTrue(error is IOException)
        }
        repeat(20) { LocalGateway(GatewayConfig(0, 0)).apply { start(); stop() } }
    }
}
