package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiControlGateTest {
    private val ordinary = listOf("one.example", "two.example", "three.example")
    private val target = listOf("youtube.example")
    private fun ok(host: String) = DpiProbe.Result(host, true, 100, 4096, "HTTP 200", ProbeStage.OK, 200)
    private fun denied(host: String) = DpiProbe.Result(host, false, 100, 0, "HTTP 403", ProbeStage.HTTP_STATUS, 403)
    private fun blocked(host: String) = DpiProbe.Result(host, false, 100, 0, "timeout", ProbeStage.TLS)

    @Test fun rejectsProvenDescendingOffsetsButDoesNotGuessComplexOrIndependentGroups() {
        val old = "-f-1 -t8 -n {sni} -Qr -s1+s"
        assertNotNull(DpiStrategySafety.reason(old))
        assertNotNull(DpiStrategySafety.reason("-s1+s -d30+s -s14+s"))
        assertNotNull(DpiStrategySafety.reason("--split=7 --disorder 1"))
        assertNotNull(DpiStrategySafety.reason("-f-43 -f-85"))
        assertNull(DpiStrategySafety.reason("-s1+s -s3+s -r1+s"))
        assertNull(DpiStrategySafety.reason("-s9+s -At -s1+s"))
        assertNull(DpiStrategySafety.reason("-f-204 -s1:5+sm"))
        assertTrue(DpiStrategySafety.backwardsLog("split cancel: pos=1740-415, n=1741"))
        assertFalse(DpiStrategySafety.backwardsLog("split cancel: pos=0--1, n=1741"))
        assertFalse(DpiStrategySafety.backwardsLog("split cancel: pos=415-415, n=1741"))
        val fixed = DpiPresets.all.first { it.id == "fake" }.line
        assertNull(DpiStrategySafety.reason(fixed))
        assertTrue(DpiStrategies.all.contains(fixed))
        assertFalse(DpiStrategies.all.contains(old))
    }

    @Test fun failingAnyControlSkipsAllTargetProbes() {
        val requests = mutableListOf<List<String>>()
        val round = DpiControlGate.controlFirst(ordinary, target, { hosts ->
            requests += hosts
            hosts.map { if (it == ordinary[2]) denied(it) else ok(it) }
        })
        assertNotNull(round.error)
        assertTrue(round.error!!.contains(ordinary[2]))
        assertEquals(listOf(ordinary), requests)
        assertFalse(round.results.any { it.host in target })
    }

    @Test fun stoppedVerificationProcessAlsoSkipsTargetProbes() {
        val requests = mutableListOf<List<String>>()
        val round = DpiControlGate.controlFirst(ordinary, target, { hosts ->
            requests += hosts; hosts.map(::ok)
        }, invalid = { true })
        assertNotNull(round.error)
        assertEquals(listOf(ordinary), requests)
    }

    @Test fun passingAllControlsChecksTargetsAfterward() {
        val requests = mutableListOf<List<String>>()
        val round = DpiControlGate.controlFirst(ordinary, target, { hosts ->
            requests += hosts; hosts.map(::ok)
        })
        assertNull(round.error)
        assertEquals(listOf(ordinary, target), requests)
        assertEquals(ordinary + target, round.results.map { it.host })
    }

    @Test fun requiresTwoRoundsAndAllOriginallyAccessibleControls() {
        val base = listOf(ok(ordinary[0]), ok(ordinary[1]), blocked(ordinary[2]))
        val safe = listOf(ok(ordinary[0]), ok(ordinary[1]))
        val bad = listOf(ok(ordinary[0]), denied(ordinary[1]))
        assertFalse(DpiControlGate.assess(ordinary, base, listOf(safe)).ok)
        assertFalse(DpiControlGate.assess(ordinary, base, listOf(safe, bad)).ok)
        assertFalse(DpiControlGate.assess(ordinary, ordinary.map(::blocked), listOf(safe, safe)).ok)
        val passed = DpiControlGate.assess(ordinary, base, listOf(safe, safe))
        assertTrue(passed.ok)
        assertEquals(ordinary.take(2), passed.controls)
    }

    @Test fun constructorEditsDoNotReplaceLastAcceptedStrategy() {
        val saved = DpiConfig(line = "-s1", sni = "example.com", hostsOnly = true, hosts = "example.com")
        val draft = saved.copy(mode = "vpn_only", apps = setOf("app"), line = "-s9+s -s1+s",
            useSimple = true, simple = DpiSimple(position = 3), sni = "other.example", hostsOnly = false)
        val stored = DpiControlGate.persistedWhileEditing(saved, draft)
        assertEquals(saved.copy(mode = draft.mode, apps = draft.apps), stored)
        assertTrue(DpiControlGate.strategyDiffers(saved, draft))
        assertFalse(DpiControlGate.strategyDiffers(saved, stored))
        assertNotEquals(DpiControlGate.identity(saved, "wifi"), DpiControlGate.identity(saved, "cell"))
        assertNotEquals(DpiControlGate.identity(saved, "wifi"), DpiControlGate.identity(draft, "wifi"))
    }
}
