package ms.contour.scope.diagnostics

import org.junit.Assert.*
import org.junit.Test
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.UnknownHostException
import java.util.concurrent.CancellationException
import java.util.concurrent.Executors

class BlockingProbeTest {
    private val target = requireNotNull(ProbeTarget.parse("https://chatgpt.com/"))
    private val loop = InetAddress.getByName("127.0.0.1")

    @Test fun inputHasNoCredentialsTokensOrPrivateNames() {
        assertEquals("пример.рф", java.net.IDN.toUnicode(ProbeTarget.parse("пример.рф")?.host!!))
        listOf("localhost", "https://127.0.0.1", "https://a.internal", "https://user@a.example",
            "https://a.example/path", "https://a.example/?secret=1", "https://a.example/#frag",
            "file://a.example/", "https://a.example:8080").forEach { assertNull(it, ProbeTarget.parse(it)) }
    }

    @Test fun privacyRejectsLocalDnsAnswersBeforeConnecting() {
        val result = BlockingProbe.probe(target, { listOf(loop, InetAddress.getByName("100.64.1.1"),
            InetAddress.getByName("fd00::1")) }, { error("must not connect") }, {})
        assertEquals(Assessment.NO_PUBLIC_IP, BlockingProbe.assess(result))
        assertEquals(3, result.omitted)
    }

    @Test fun dnsFailureIsNotAnIpBlock() {
        val result = BlockingProbe.probe(target, { throw UnknownHostException() }, { error("must not connect") }, {})
        assertEquals(Assessment.DNS_FAILED, BlockingProbe.assess(result))
        assertEquals(Reading.NO_ADDRESS, result.dns.reading)
    }

    @Test fun cancellationIsNotAReportedBlock() {
        assertThrows(CancellationException::class.java) {
            BlockingProbe.probe(target, { error("must not resolve") }, { error("must not connect") }, { throw CancellationException() })
        }
    }

    @Test fun tcpTimeoutIsOnlyAStageFailure() {
        val address = InetAddress.getByName("93.184.215.14")
        val result = BlockingProbe.probe(target, { listOf(address) }, {
            object : Socket() {
                override fun connect(endpoint: java.net.SocketAddress?, timeout: Int) { throw SocketTimeoutException() }
            }
        }, {})
        assertEquals(Assessment.TCP_UNREACHABLE, BlockingProbe.assess(result))
        assertEquals(Reading.TIMEOUT, result.addresses.single().steps.single().reading)
    }

    @Test fun http451IsAnHttpResponseAndRedirectIsNotFollowed() {
        fixture("HTTP/1.1 451 Unavailable\r\nConnection: close\r\n\r\n") { result, request ->
            assertEquals(Assessment.HTTP_DENIED, BlockingProbe.assess(result))
            assertEquals(451, result.addresses.single().steps.last().http)
            assertTrue(request.startsWith("GET / HTTP/1.1"))
            assertFalse(request.contains("Cookie:"))
            assertFalse(request.contains("Authorization:"))
        }
        fixture("HTTP/1.1 302 Found\r\nLocation: https://unrelated.example/\r\n\r\n") { result, _ ->
            assertEquals(302, result.addresses.single().steps.last().http)
            assertEquals(Assessment.REACHABLE, BlockingProbe.assess(result))
        }
    }

    @Test fun rejectsNonHttpAndHandlesInformationalResponse() {
        fixture("hello\n") { result, _ -> assertEquals(Reading.INVALID_HTTP, result.addresses.single().steps.last().reading) }
        fixture("HTTP/1.1 103 Early Hints\r\n\r\nHTTP/1.1 200 OK\r\n\r\n") { result, _ ->
            assertEquals(200, result.addresses.single().steps.last().http)
        }
    }

    @Test fun mixedIpv4AndIpv6ResultsAreNotReportedAsBlockedService() {
        val result = HostProbe(target, ProbeStep(Stage.DNS, Reading.OK, 1),
            listOf(AddressProbe("93.184.215.14", false, listOf(ProbeStep(Stage.HTTP, Reading.OK, 30, http = 200))),
                AddressProbe("2001:4860::1", true, listOf(ProbeStep(Stage.TCP, Reading.NO_ROUTE, 1)))), 0)
        assertEquals(Assessment.MIXED, BlockingProbe.assess(result))
        assertEquals(ServiceStatus.PARTIAL, BlockingProbe.serviceStatus(listOf(result)))
        assertTrue(BlockingProbe.report("Wi-Fi", listOf(result)).contains("не доказывает"))
    }

    @Test fun comparisonDistinguishesTlsFailureOnTheSameIp() {
        val dns = ProbeStep(Stage.DNS, Reading.OK, 1)
        val ip = "93.184.215.14"
        val first = HostProbe(target, dns, listOf(AddressProbe(ip, false,
            listOf(ProbeStep(Stage.HTTP, Reading.OK, 5, http = 200)))), 0)
        val second = HostProbe(target, dns, listOf(AddressProbe(ip, false,
            listOf(ProbeStep(Stage.TCP, Reading.OK, 2), ProbeStep(Stage.TLS, Reading.RESET, 2)))), 0)
        assertTrue(BlockingProbe.compare(second, first)!!.contains("тот же IP"))
        assertTrue(BlockingProbe.compare(second, first)!!.contains("TLS"))
        assertNull(BlockingProbe.compare(first, first))
    }

    @Test fun plainRussianDiagnosisDistinguishesHttp451FromTlsAndDns() {
        fixture("HTTP/1.1 451 Unavailable\r\nConnection: close\r\n\r\n") { result, _ ->
            assertTrue(BlockingExplanation.explain(result).title.contains("451"))
            assertTrue(BlockingExplanation.explain(result).reason.contains("нельзя определить"))
        }
        val dns = ProbeStep(Stage.DNS, Reading.NO_ADDRESS, 1)
        assertTrue(BlockingExplanation.dnsDifference(dns, listOf("8.8.8.8")).contains("различие"))
        assertTrue(BlockingExplanation.dnsDifference(dns.copy(reading = Reading.OK, detail = "1.1.1.1"),
            listOf("8.8.8.8")).contains("не является блокировкой"))
        val ssl = HostProbe(target, dns.copy(reading = Reading.OK), listOf(AddressProbe("1.1.1.1", false,
            listOf(ProbeStep(Stage.TCP, Reading.OK, 1), ProbeStep(Stage.TLS, Reading.RESET, 1)))), 0)
        assertEquals("Обрыв на TLS", BlockingExplanation.explain(ssl).title)
    }

    @Test fun liveStagesUseActualMeasuredFailure() {
        val observed = mutableListOf<ProbeStep>()
        val result = BlockingProbe.probe(target, { throw UnknownHostException() }, { error("must not connect") }, {},
            onStep = { _, step -> observed += step })
        assertEquals(listOf(result.dns), observed)
        assertEquals(Reading.NO_ADDRESS, observed.single().reading)
    }

    @Test fun requestedServicesAreInTheCatalog() {
        val titles = ServiceCatalog.all.map { it.title }
        assertEquals(titles.distinct(), titles)
        assertTrue(titles.containsAll(listOf("WhatsApp", "Viber", "Telegram", "Signal", "Messenger", "ChatGPT / Codex")))
        assertEquals(ServiceCatalog.all.flatMap { it.targets }.distinctBy { it.host }.size,
            ServiceCatalog.all.sumOf { it.targets.size })
    }

    private fun fixture(response: String, assertion: (HostProbe, String) -> Unit) {
        ServerSocket(0, 1, loop).use { server ->
            server.soTimeout = 2000
            val executor = Executors.newSingleThreadExecutor()
            try {
                val incoming = executor.submit<String> {
                    server.accept().use { socket ->
                        socket.soTimeout = 2000
                        val request = socket.getInputStream().bufferedReader().let { reader ->
                            generateSequence { reader.readLine()?.takeUnless(String::isEmpty) }.joinToString("\n")
                        }
                        socket.getOutputStream().write(response.toByteArray(Charsets.US_ASCII))
                        request
                    }
                }
                val result = BlockingProbe.probe(ProbeTarget("fixture.example", server.localPort, false),
                    { listOf(loop) }, ::Socket, {}, allowLocalForFixture = true)
                assertion(result, incoming.get(3, java.util.concurrent.TimeUnit.SECONDS))
            } finally { executor.shutdownNow() }
        }
    }
}
