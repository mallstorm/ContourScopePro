package ms.contour.scope.uce

import kotlinx.coroutines.async
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test

class UcePolicyTest {
    private val t0 = 1_000_000_000L
    private fun ok(at: Long, ms: Long = 100) = CheckResult(Outcome.SUCCESS, ms, https = true, at = at)
    private fun bad(at: Long) = CheckResult(Outcome.FAILURE, reason = "x", at = at)

    @Test fun slowIsNotDead() {
        val s = StatusPolicy.apply(server(1, status = ServerStatus.UNTESTED), ok(t0, 4000))
        assertEquals(ServerStatus.SLOW, s.status); assertTrue(s.status.working)
    }

    @Test fun deadNeedsSeveralSpacedFailures() {
        var s = server(1, status = ServerStatus.UNTESTED)
        repeat(10) { s = StatusPolicy.apply(s, bad(t0 + it * 1000L)) }
        assertNotEquals(ServerStatus.DEAD, s.status)
        s = StatusPolicy.apply(s, bad(t0 + 6 * 60_000)); s = StatusPolicy.apply(s, bad(t0 + 12 * 60_000))
        assertEquals(ServerStatus.DEAD, s.status)
        assertEquals(ServerStatus.VERIFIED, StatusPolicy.apply(s, ok(t0 + 20 * 60_000)).status)
    }

    @Test fun inconclusiveKeepsStatistics() {
        val good = StatusPolicy.apply(server(1, status = ServerStatus.UNTESTED), ok(t0))
        val after = StatusPolicy.apply(good, CheckResult(Outcome.INCONCLUSIVE, reason = "нет сети", at = t0 + 1000))
        assertEquals(good.status, after.status); assertEquals(good.checks, after.checks); assertEquals(0, after.failureStreak)
    }

    @Test fun fewSamplesLowerRating() {
        var s = StatusPolicy.apply(server(1, status = ServerStatus.UNTESTED), ok(t0)); val one = s.score
        repeat(6) { s = StatusPolicy.apply(s, ok(t0 + (it + 1) * 60_000L)) }
        assertTrue(s.score > one); assertTrue(s.score <= 100)
    }

    @Test fun anonymityNeedsReference() {
        assertEquals(Anonymity.UNKNOWN, AnonymityClassifier.classify("", "2.2.2.2", emptyMap()))
        assertEquals(Anonymity.UNKNOWN, AnonymityClassifier.classify("1.1.1.1", "2.2.2.2", null))
        assertEquals(Anonymity.TRANSPARENT, AnonymityClassifier.classify("1.1.1.1", "2.2.2.2", mapOf("x-forwarded-for" to "1.1.1.1")))
        assertEquals(Anonymity.ANONYMOUS, AnonymityClassifier.classify("1.1.1.1", "2.2.2.2", mapOf("via" to "proxy")))
        assertEquals(Anonymity.ELITE, AnonymityClassifier.classify("1.1.1.1", "2.2.2.2", mapOf("host" to "a")))
        assertEquals(Anonymity.ANONYMOUS, AnonymityClassifier.merge(Anonymity.ELITE, Anonymity.ANONYMOUS))
    }

    @Test fun massFailureCauses() {
        fun cause(net: Boolean = true, dns: Boolean = true, vpn: Boolean = false, code: Int) =
            MassFailureAnalyzer.analyze(NetworkProbe(net, dns, vpn, listOf(code to 204)))
        assertEquals(MassFailureCause.NO_INTERNET, cause(net = false, code = 0))
        assertEquals(MassFailureCause.DNS, cause(dns = false, code = 0))
        assertEquals(MassFailureCause.RATE_LIMIT, cause(code = 429))
        assertEquals(MassFailureCause.TARGETS_DOWN, cause(code = 500))
        assertEquals(MassFailureCause.ROUTING, cause(code = 0))
        assertEquals(MassFailureCause.FOREIGN_VPN, cause(vpn = true, code = 204))
        assertTrue(MassFailureAnalyzer.serversAtFault(cause(code = 204)))
        val guard = FailureGuard(threshold = 3) { MassFailureCause.NO_INTERNET }
        val outcomes = List(5) { guard.filter(bad(t0)).outcome }
        assertEquals(listOf(Outcome.FAILURE, Outcome.FAILURE, Outcome.INCONCLUSIVE, Outcome.INCONCLUSIVE, Outcome.INCONCLUSIVE), outcomes)
    }

    @Test fun scanPreflightAndNetworkChangesProtectServerRating() {
        var now = 0L
        var route = MassFailureCause.NO_INTERNET
        var probes = 0
        val guard = FailureGuard(threshold = 3, ttlMs = 100, clock = { now }) { probes++; route }
        assertEquals(MassFailureCause.NO_INTERNET, guard.prepare("wifi"))
        assertEquals(Outcome.INCONCLUSIVE, guard.filter(bad(t0), "wifi").outcome)
        assertEquals(1, probes)
        route = MassFailureCause.SERVERS
        // Старый результат, полученный в момент смены маршрута, не является отказом.
        assertEquals(Outcome.INCONCLUSIVE, guard.filter(bad(t0), "4g").outcome)
        assertEquals(2, probes)
        assertEquals(Outcome.FAILURE, guard.filter(bad(t0), "4g").outcome)
        now += 101
        route = MassFailureCause.DNS
        assertEquals(Outcome.INCONCLUSIVE, guard.filter(bad(t0), "4g").outcome)
        assertEquals(3, probes)
        route = MassFailureCause.FOREIGN_VPN
        assertEquals(Outcome.INCONCLUSIVE, guard.filter(bad(t0), "vpn").outcome)
        assertEquals(4, probes)
    }

    @Test fun mixedControlResourcesDoNotCondemnServers() {
        assertEquals(MassFailureCause.RATE_LIMIT,
            MassFailureAnalyzer.analyze(NetworkProbe(true, true, false, listOf(204 to 204, 429 to 204))))
        assertEquals(MassFailureCause.TARGETS_DOWN,
            MassFailureAnalyzer.analyze(NetworkProbe(true, true, false, listOf(204 to 204, 0 to 204))))
    }

    @Test fun targetsAreExcludedAndRecovered() {
        var now = 0L
        val manager = TargetManager(clock = { now })
        val first = manager.pick(TargetCategory.HTTPS, 1).single()
        repeat(2) { manager.reportDirect(first, false) }
        repeat(6) { assertNotEquals(first.id, manager.pick(TargetCategory.HTTPS, 1).single().id) }
        now += 11 * 60_000
        assertTrue((1..4).any { manager.pick(TargetCategory.HTTPS, 1).single().id == first.id })
    }

    @Test fun limiterStopsLoops() {
        var now = 0L
        val limiter = SwitchLimiter(maxPerWindow = 3, clock = { now })
        repeat(3) { limiter.attempt(); limiter.success() }
        assertTrue(limiter.waitMs() > 0)
        now += 11 * 60_000
        assertEquals(0L, limiter.waitMs())
        limiter.attempt(); limiter.failure(); assertTrue(limiter.waitMs() > 0)
    }

    @Test fun reserveRespectsRules() {
        val list = listOf(server(1, score = 10), server(2, score = 90, country = "US"), server(3, score = 80),
            server(4, status = ServerStatus.DEAD, score = 99), server(5, Protocol.SOCKS4, score = 95))
        assertEquals(listOf(5L, 2L, 3L, 1L), ReservePool.build(list, SelectionRules(), UceMode.PROXY, 10).map { it.id })
        assertEquals(listOf(5L, 2L, 3L, 1L), ReservePool.build(list, SelectionRules(), UceMode.VPN, 10).map { it.id })
        assertEquals(listOf(3L, 1L), ReservePool.build(list, SelectionRules(country = "de", protocol = Protocol.HTTP), UceMode.PROXY, 10).map { it.id })
        assertEquals(3, ReservePool.size(1)); assertEquals(30, ReservePool.size(100))
    }

    private class Host(var list: List<ServerRecord>) : ConnectionHost {
        var online = true
        val reserve = ArrayList<Long>()
        override fun candidates() = list
        override suspend fun recheck(server: ServerRecord): CheckResult? = CheckResult(Outcome.SUCCESS, 10)
        override fun networkAvailable() = online
        override fun record(server: ServerRecord, result: CheckResult) { }
        override fun reserveChanged(ids: List<Long>) { reserve.clear(); reserve += ids }
        override fun sessionStart(mode: UceMode, server: ServerRecord) = 1L
        override fun sessionUpdate(id: Long, text: String, ended: Boolean) { }
        override fun log(text: String) { }
    }

    private class FakeTransport : Transport {
        val broken = HashSet<Long>(); var current = 0L; var starts = 0; var running = 0
        override suspend fun start(server: ServerRecord) { current = server.id; starts++; running = 1 }
        override suspend fun verify() = if (current in broken) CheckResult(Outcome.FAILURE, reason = "обрыв") else CheckResult(Outcome.SUCCESS, 50, exitIp = "9.9.9.9")
        override suspend fun stop() { running = 0 }
    }

    @Test fun connectedOnlyAfterVerifiedTraffic() = runBlocking {
        val transport = FakeTransport().apply { broken += 1 }
        val manager = ConnectionManager(Host(listOf(server(1))), { transport }, { ConnectionSettings() })
        assertFalse(manager.connect(UceMode.PROXY, server(1)))
        assertEquals(ConnectionState.FAILED, manager.state.value.state)
        assertFalse(ConnectionState.CONNECTED in manager.transitions)
        assertEquals(0, transport.running)
    }

    @Test fun failoverAfterRepeatedFailureButNotWithoutNetwork() = runBlocking {
        val transport = FakeTransport(); val host = Host(listOf(server(1, score = 90), server(2, score = 80)))
        val manager = ConnectionManager(host, { transport }, { ConnectionSettings() })
        assertTrue(manager.connect(UceMode.PROXY)); assertEquals(1L, manager.state.value.server!!.id)
        transport.broken += 1
        host.online = false; repeat(3) { manager.healthTick() }
        assertEquals(ConnectionState.RECONNECTING, manager.state.value.state); assertEquals(1L, manager.state.value.server!!.id)
        host.online = true; manager.healthTick()
        assertEquals(ConnectionState.DEGRADED, manager.state.value.state)
        manager.healthTick()
        assertEquals(ConnectionState.CONNECTED, manager.state.value.state); assertEquals(2L, manager.state.value.server!!.id)
        assertEquals(1, manager.state.value.switches.size)
        manager.disconnect(); assertEquals(ConnectionState.DISCONNECTED, manager.state.value.state); assertEquals(0, transport.running)
    }

    @Test fun allReserveFailingEndsWithoutFalseSuccess() = runBlocking {
        val transport = FakeTransport(); val host = Host(listOf(server(1, score = 90), server(2, score = 80), server(3, score = 70)))
        val manager = ConnectionManager(host, { transport }, { ConnectionSettings() })
        assertTrue(manager.connect(UceMode.PROXY))
        transport.broken += listOf(1L, 2L, 3L)
        repeat(3) { manager.healthTick() }
        assertNotEquals(ConnectionState.CONNECTED, manager.state.value.state)
        manager.disconnect(); assertEquals(0, transport.running)
    }

    @Test fun timedRotationAndConcurrentConnect() = runBlocking {
        var now = 0L
        val transport = FakeTransport()
        val manager = ConnectionManager(Host(listOf(server(1, score = 90), server(2, score = 80))), { transport },
            { ConnectionSettings(rotation = RotationMode.TIMED, rotationMinutes = 5) }, SwitchLimiter(clock = { now }), { now })
        val a = async { manager.connect(UceMode.PROXY, server(1)) }; val b = async { manager.connect(UceMode.PROXY, server(1)) }
        assertTrue(a.await() && b.await())
        manager.healthTick(); assertEquals(1L, manager.state.value.server!!.id)
        now += 5 * 60_000 + 1; manager.healthTick()
        assertEquals(2L, manager.state.value.server!!.id)
        manager.disconnect()
    }

    @Test fun routesNeverFallBackSilently() {
        assertTrue(RouteResolver.resolve(NetworkRoute.UCE_PROXY, Traffic.UDP, RouteContext(gatewaySocksPort = 1)) is RouteDecision.Refused)
        assertTrue(RouteResolver.resolve(NetworkRoute.UCE_PROXY, Traffic.TCP, RouteContext()) is RouteDecision.Refused)
        assertTrue(RouteResolver.resolve(NetworkRoute.TOR, Traffic.TCP, RouteContext()) is RouteDecision.Refused)
        assertNull((RouteResolver.resolve(NetworkRoute.SYSTEM_DEFAULT, Traffic.TCP, RouteContext()) as RouteDecision.Allowed).proxy)
    }

}
