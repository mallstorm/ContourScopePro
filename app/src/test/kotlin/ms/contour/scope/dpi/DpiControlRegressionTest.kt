package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiControlRegressionTest {
    private val ordinary=listOf("one.example","two.example","three.example")
    private val targets=listOf("video.example","cdn.example")
    private fun ok(host:String)=DpiProbe.Result(host,true,90,4096,"HTTP 200",ProbeStage.OK,200)
    private fun denied(host:String)=DpiProbe.Result(host,false,90,0,"HTTP 403",ProbeStage.HTTP_STATUS,403)
    private fun timeout(host:String)=DpiProbe.Result(host,false,90,0,"TLS: тайм-аут",ProbeStage.TLS)

    @Test fun quickMeasuresTargetsBeforeSingleControlAndDoesNotFabricateZeroAccess() {
        val calls=mutableListOf<String>()
        val round=DpiControlGate.quickRound(ordinary.take(1),targets,
            probe={ calls+="targets";it.map(::ok) },
            controlProbe={ calls+="candidate";it.map(::denied) },
            direct={ calls+="ordinary";it.map(::denied) })
        assertEquals(listOf("targets","candidate","ordinary","candidate"),calls)
        assertTrue(round.uncertain)
        assertNotNull(round.error)
        assertEquals(targets,round.results.filter { it.ok }.map { it.host })
        val score=StrategyScore("-s1",2,2,90,false,false,controlUncertain=true)
        assertTrue(DpiScoring.finalist(score))
        assertFalse(DpiScoring.recommendable(score))
        assertNull(DpiScoring.bestForAuto(SearchProgress(finished=true,verified=true,network="wifi"),"wifi",false,listOf(score)))
    }

    @Test fun transientControlDenialThenRealResponseIsNotARegression() {
        val round=DpiControlGate.confirm(ordinary, listOf(ok(ordinary[0]),denied(ordinary[1]),ok(ordinary[2])),
            direct={ assertEquals(listOf(ordinary[1]),it);it.map(::ok) },
            retry={ assertEquals(listOf(ordinary[1]),it);it.map(::ok) })
        assertNull(round.error)
        assertFalse(round.uncertain)
        assertEquals(3,round.results.count { it.ok })
    }

    @Test fun repeatedCandidateOnlyFailureStillBlocksFullTargetProbes() {
        val calls=mutableListOf<List<String>>()
        val failed=ordinary[1]
        val round=DpiControlGate.controlFirst(ordinary,targets,
            probe={ calls+=it;it.map { h -> if(h==failed)timeout(h) else ok(h) } },
            direct={ it.map(::ok) })
        assertEquals(listOf(ordinary,listOf(failed)),calls)
        assertFalse(round.uncertain)
        assertTrue(round.error!!.contains("только с DPI"))
        assertFalse(round.results.any { it.host in targets })
        val score=StrategyScore("-s1",2,2,90,false,false,controlUncertain=false)
        assertFalse(DpiScoring.finalist(score))
        assertFalse(DpiScoring.recommendable(score))
    }

    @Test fun directFailureIsInconclusiveAndNeverAuthorizesApply() {
        val round=DpiControlGate.confirm(ordinary,listOf(ok(ordinary[0]),denied(ordinary[1]),ok(ordinary[2])),
            direct={ it.map(::denied) }, retry={ it.map(::denied) })
        assertTrue(round.uncertain)
        assertTrue(round.error!!.contains("без DPI"))
        assertFalse(DpiControlGate.assess(ordinary,ordinary.map(::ok),listOf(round.results,round.results)).ok)
    }

    @Test fun noOrdinaryBaselineStillYieldsTargetDiagnosticsButNotRecommendation() {
        val round=DpiControlGate.quickRound(emptyList(),targets,{ it.map(::ok) },{ it.map(::ok) },{ error("No direct comparison without control") })
        assertTrue(round.uncertain)
        assertEquals(2,round.results.count { it.ok })
        assertNotNull(round.error)
        assertFalse(DpiScoring.recommendable(StrategyScore("-s1",2,2,90,false,false,controlUncertain=true)))
    }

    @Test fun fullControlStillRequiresAllAccessibleSitesInTwoSeparateRounds() {
        val base=ordinary.map(::ok)
        val round=DpiControlGate.controlFirst(ordinary,targets,{ it.map(::ok) },
            invalid={ false },direct={ error("healthy controls need no extra direct probes") })
        assertNull(round.error)
        assertEquals(ordinary+targets,round.results.map { it.host })
        assertFalse(DpiControlGate.assess(ordinary,base,listOf(round.results)).ok)
        assertTrue(DpiControlGate.assess(ordinary,base,listOf(round.results,round.results)).ok)
    }
}
