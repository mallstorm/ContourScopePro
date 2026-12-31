package ms.contour.scope.net

import android.app.Application
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.io.ByteArrayInputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28, 35], application = Application::class)
class LocalDiscoveryPolicyTest {
    private val gateway = "192.168.188.22"
    private fun xml(presentation: String = "/admin", type: String = "urn:schemas-upnp-org:device:InternetGatewayDevice:1") =
        """<root xmlns="urn:schemas-upnp-org:device-1-0"><device><deviceType>$type</deviceType><friendlyName>Owned router</friendlyName><manufacturer>Fixture</manufacturer><modelName>Model 22</modelName><presentationURL>$presentation</presentationURL><deviceList><device><modelName>Foreign nested model</modelName></device></deviceList></device></root>"""
    @Test fun exactPrivateGatewayAndBoundedPresence() {
        assertTrue(LocalDiscoveryPolicy.gatewayV4("192.168.188.13",24,gateway))
        assertFalse(LocalDiscoveryPolicy.gatewayV4("192.168.188.13",24,"192.168.1.1"))
        assertFalse(LocalDiscoveryPolicy.gatewayV4("192.168.188.13",24,"192.168.188.255"))
        assertFalse(LocalDiscoveryPolicy.gatewayV4("192.168.188.13",24,"8.8.8.8"))
        val targets = LocalDiscoveryPolicy.presenceTargets("192.168.188.13",24,gateway,setOf("192.168.188.7"))
        assertEquals(251, targets.size); assertEquals(targets.size, targets.toSet().size)
        assertEquals("192.168.188.1", targets.first()); assertEquals("192.168.188.254", targets.last())
        assertFalse(targets.contains(gateway)); assertFalse(targets.contains("192.168.188.13")); assertFalse(targets.contains("192.168.188.7"))
        assertEquals(listOf("192.168.188.14"),LocalDiscoveryPolicy.presenceTargets("192.168.188.13",30,null,emptySet()))
        val bounded=LocalDiscoveryPolicy.presenceTargets("192.168.188.13",16,gateway,emptySet())
        assertTrue(bounded.isNotEmpty()&&bounded.size<=254&&bounded.all{it.startsWith("192.168.188.")})
        assertFalse(LocalDiscoveryPolicy.presenceEligible("192.168.188.13",16,gateway,"192.168.189.14"))
        assertTrue(LocalDiscoveryPolicy.presenceTargets("8.8.8.9",24,null,emptySet()).isEmpty())
        assertTrue(LocalDiscoveryPolicy.presenceTargets("fe80::1",64,null,emptySet()).isEmpty())
    }

    @Test fun numericIPv6PrefixWorksBeforeApi33() {
        fun address(value: String) = InetAddress.getByName(value).address
        assertTrue(LocalDiscoveryPolicy.samePrefix(address("fd12:3456:789a:bcde::1"),address("fd12:3456:789a:bcde:ffff::2"),64))
        assertFalse(LocalDiscoveryPolicy.samePrefix(address("fd12:3456:789a:bcde::1"),address("fd12:3456:789a:bcdf::1"),64))
        val first=address("fd12:3456:789a:bcde:ab80::1")
        assertTrue(LocalDiscoveryPolicy.samePrefix(first,address("fd12:3456:789a:bcde:abff::1"),73))
        assertFalse(LocalDiscoveryPolicy.samePrefix(first,address("fd12:3456:789a:bcde:ab00::1"),73))
        assertTrue(LocalDiscoveryPolicy.samePrefix(first,first.copyOf(),128))
        assertFalse(LocalDiscoveryPolicy.samePrefix(first,address("fd12:3456:789a:bcde:ab80::2"),128))
        assertFalse(LocalDiscoveryPolicy.samePrefix(first,byteArrayOf(1,2,3,4),64))
        assertFalse(LocalDiscoveryPolicy.samePrefix(first,first,0)); assertFalse(LocalDiscoveryPolicy.samePrefix(first,first,129))
    }

    @Test fun strictRouterUrlAndDescriptionEvidence() {
        val uri = LocalDiscoveryPolicy.endpoint("http://$gateway:8080/root.xml", gateway)!!
        assertEquals("http://$gateway:8080/admin", LocalDiscoveryPolicy.presentation("/admin",uri,gateway).toString())
        for (url in listOf("http://192.168.188.23/", "https://8.8.8.8/", "http://router.local/", "file://$gateway/a", "http://name:secret@$gateway/", "http://$gateway/?token=secret", "http://$gateway/#fragment", "http://$gateway/%2e%2e/admin", "http://$gateway/../admin", "http://$gateway:0/", "http://$gateway:65536/", "http://192.168.188.022/"))
            assertNull(url, LocalDiscoveryPolicy.endpoint(url,gateway))
        assertNull(LocalDiscoveryPolicy.presentation("//8.8.8.8/",uri,gateway))
        assertNull(LocalDiscoveryPolicy.presentation("https://192.168.188.23/admin",uri,gateway))
        val d = ScopedLanDiscovery.parseDescription(xml().toByteArray())!!
        assertEquals("Fixture",d.vendor); assertEquals("Model 22",d.model); assertEquals("/admin",d.presentation)
        assertNull(ScopedLanDiscovery.parseDescription(xml(type="urn:schemas-upnp-org:device:MediaServer:1").toByteArray()))
        assertNull(ScopedLanDiscovery.parseDescription(("<!DOCTYPE root [<!ENTITY e SYSTEM 'file:///not-read'>]>"+xml()).toByteArray()))
        assertNull(ScopedLanDiscovery.parseDescription(xml().replace("</modelName>","</modelName><modelName>duplicate</modelName>").toByteArray()))
        val foreignModel = xml().replace("<modelName>Model 22</modelName>", "<x:modelName xmlns:x=\"urn:foreign\">not the device model</x:modelName>")
        assertEquals("", ScopedLanDiscovery.parseDescription(foreignModel.toByteArray())?.model)
        val foreignDeviceType = xml().replace("<deviceType>", "<x:deviceType xmlns:x=\"urn:foreign\">").replace("</deviceType>", "</x:deviceType>")
        assertNull(ScopedLanDiscovery.parseDescription(foreignDeviceType.toByteArray()))
        assertNull(ScopedLanDiscovery.parseDescription(xml().replace("<device>", "<device xmlns=\"urn:foreign\">").toByteArray()))
        assertNull(ScopedLanDiscovery.parseDescription(ByteArray(65537)))
        assertFalse(LocalDiscoveryPolicy.eligibleWebStatus(302)); assertTrue(LocalDiscoveryPolicy.eligibleWebStatus(401))
        assertEquals("http://$gateway:8080/login", LocalDiscoveryPolicy.webRedirect(uri,302,"/login",gateway).toString())
        assertNull(LocalDiscoveryPolicy.webRedirect(uri,302,"https://8.8.8.8/",gateway))
        assertNull(LocalDiscoveryPolicy.webRedirect(uri,302,"/login?token=x",gateway))
        val secure = LocalDiscoveryPolicy.endpoint("https://$gateway/", gateway)!!
        assertNull(LocalDiscoveryPolicy.webRedirect(secure,302,"http://$gateway/login",gateway))
    }

    @Test fun actualOwnedLoopbackHttpRequestResponseNoRedirectOrCredentials() {
        val owner = LocalDiscoveryPolicy.Owner { true }
        val pool = Executors.newSingleThreadExecutor()
        try {
            ServerSocket(0, 4, InetAddress.getByName("127.0.0.1")).use { server ->
                val response = xml().toByteArray()
                val actual = pool.submit<List<String>> {
                    server.accept().use { socket ->
                        socket.soTimeout = 2000
                        val input = socket.getInputStream().bufferedReader(Charsets.US_ASCII)
                        val lines = mutableListOf<String>()
                        while (true) { val line = input.readLine() ?: error("fixture EOF"); if (line.isEmpty()) break; lines.add(line) }
                        socket.getOutputStream().apply { write("HTTP/1.1 200 OK\r\nContent-Length: ${response.size}\r\nConnection: close\r\n\r\n".toByteArray()); write(response); flush() }
                        lines
                    }
                }
                Socket(InetAddress.getByName("127.0.0.1"), server.localPort).use { socket ->
                    socket.soTimeout=2000
                    val uri = LocalDiscoveryPolicy.endpoint("http://$gateway/root.xml",gateway)!!
                    // This is an owned loopback transport injected only into the
                    // post-binding parser; production request uses exact LAN socket.
                    val r = ScopedLanDiscovery.exchangeHttp(socket,uri,true,owner,System.nanoTime()+3_000_000_000L)
                    assertEquals(200,r.status); assertEquals("Model 22",ScopedLanDiscovery.parseDescription(r.body)?.model)
                }
                val request = actual.get(3,TimeUnit.SECONDS)
                assertEquals(listOf("GET /root.xml HTTP/1.1","Host: $gateway","Connection: close","Accept-Encoding: identity"),request)
            }
        } finally { pool.shutdownNow() }
        fun parse(text: String, get: Boolean = true) = ScopedLanDiscovery.readHttp(ByteArrayInputStream(text.toByteArray()),get,owner,System.nanoTime()+2_000_000_000L)
        assertEquals(302, parse("HTTP/1.1 302 Found\r\nLocation: https://8.8.8.8/\r\n\r\n").status)
        assertEquals("abc",parse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n").body.toString(Charsets.UTF_8))
        assertTrue(runCatching { parse("HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\n") }.isFailure)
        assertTrue(runCatching { parse("HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n") }.isFailure)
        owner.cancel()
        assertTrue(runCatching { parse("HTTP/1.1 200 OK\r\n\r\n") }.isFailure)
    }

    @Test fun boundedHeaderParserDoesNotSampleAndroidScopePerByte() {
        val queries = java.util.concurrent.atomic.AtomicInteger()
        val owner = LocalDiscoveryPolicy.Owner { queries.incrementAndGet(); true }
        val response = "HTTP/1.1 200 OK\r\n" + (1..4).joinToString("") { "X-Owned-$it: " + "x".repeat(3000) + "\r\n" } +
            "Content-Length: 32768\r\n\r\n" + "q".repeat(32768)
        val result = ScopedLanDiscovery.readHttp(ByteArrayInputStream(response.toByteArray()), true, owner, System.nanoTime()+3_000_000_000L)
        assertEquals(32768,result.body.size)
        assertTrue("Expected bounded whole-scope checks, actual ${queries.get()}", queries.get() in 3..32)
        // Revoke at a read boundary, before the already-received bytes may publish.
        val revoked = LocalDiscoveryPolicy.Owner { true }
        val input = object: ByteArrayInputStream(response.toByteArray()) {
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                val n = super.read(b,off,len); revoked.cancel(); return n
            }
        }
        assertTrue(runCatching { ScopedLanDiscovery.readHttp(input,true,revoked,System.nanoTime()+3_000_000_000L) }.isFailure)
    }

    @Test fun actualOwnedPresenceDispatchBoundAndCancellation() {
        val owner = LocalDiscoveryPolicy.Owner { true }
        val targets = LocalDiscoveryPolicy.presenceTargets("192.168.188.13", 28, gateway, setOf("192.168.188.12"))
        val pool = Executors.newSingleThreadExecutor()
        val called = java.util.concurrent.ConcurrentHashMap.newKeySet<String>()
        val active = java.util.concurrent.atomic.AtomicInteger()
        val peak = java.util.concurrent.atomic.AtomicInteger()
        try {
            ServerSocket(0, 32, InetAddress.getByName("127.0.0.1")).use { server ->
                server.soTimeout = 3000
                val accepted = pool.submit<Int> { var n = 0; repeat(targets.size) { server.accept().use { n++ } }; n }
                val result = ScopedLanDiscovery.dispatchPresence(targets, owner) { ip ->
                    assertTrue(called.add(ip))
                    val count = active.incrementAndGet(); peak.accumulateAndGet(count) { a, b -> maxOf(a, b) }
                    try { Socket(InetAddress.getByName("127.0.0.1"), server.localPort).use { PresenceProbe(true, "owned TCP connection") } }
                    finally { active.decrementAndGet() }
                }!!
                assertEquals(targets.toSet(), called); assertEquals(targets.size, result.attempted)
                assertEquals(targets.size, result.responses.size); assertEquals(targets.size, accepted.get(4,TimeUnit.SECONDS))
                assertTrue(peak.get() in 1..12)
            }
        } finally { pool.shutdownNow() }
        owner.cancel()
        assertNull(ScopedLanDiscovery.dispatchPresence(targets,owner) { error("cancelled owner dispatched") })
        val cancelled = LocalDiscoveryPolicy.Owner { true }
        assertNull(ScopedLanDiscovery.dispatchPresence(listOf("192.168.188.2"),cancelled) { cancelled.cancel(); PresenceProbe(true,"late fixture result") })
    }

    @Test fun cancellationRevokesTrackedActualSocketAndNeverResurrects() {
        var same = true
        val owner = LocalDiscoveryPolicy.Owner { same }
        val socket = Socket()
        assertTrue(owner.track(socket)); assertFalse(socket.isClosed)
        same = false; assertFalse(owner.valid()); assertTrue(socket.isClosed)
        same = true; assertFalse(owner.valid())
        val another = Socket(); assertFalse(owner.track(another)); assertTrue(another.isClosed)
    }

    @Test fun onlyExactEchoReplyCountsAsDevicePresence() {
        val nonce=ByteArray(16){it.toByte()}
        val reply=ByteArray(24).apply{System.arraycopy(nonce,0,this,8,16)}
        assertTrue(ScopedLanDiscovery.echoMatches(reply,24,nonce))
        assertFalse(ScopedLanDiscovery.echoMatches(reply,23,nonce))
        assertFalse(ScopedLanDiscovery.echoMatches(reply,25,nonce))
        assertFalse(ScopedLanDiscovery.echoMatches(reply,24,ByteArray(16){99}))
        reply[0]=3
        assertFalse(ScopedLanDiscovery.echoMatches(reply,24,nonce))
    }

}
