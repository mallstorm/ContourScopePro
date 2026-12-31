package ms.contour.scope.uce

import android.app.Application
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class AppRouteHealthRoundTest {
    private val card=AppRoute("example.app","Example",AppRoutes.DIRECT)
    private val exit=AppExit("direct",AppExit.directOutbound(),listOf(10101))
    private fun check(result:Map<Int,ExitCheck> = emptyMap(),dns:Map<String,ExitCheck> = emptyMap(),smart:Boolean=false):CardHealth {
        val configured=if(smart)card.copy(smartDns=AppSmartDns("provider",listOf("example.com")))else card
        return AppRouteHealthRound.collect(listOf(exit),listOf(listOf(card.id)),listOf(configured),result,dns,
            mapOf(card.id to CardHealth(AppRoutes.DIRECT)),now=42).health.getValue(card.id)
    }
    @Test fun untestedDirectRouteDoesNotBecomeVerifiedAndDnsNeedsOwnEvidence() {
        assertNull(check().ok);assertEquals(0L,check().checkedAt)
        assertFalse(check(mapOf(0 to ExitCheck(false,"No HTTP"))).ok!!)
        assertTrue(check(mapOf(0 to ExitCheck(true,"HTTP 403 response"))).ok!!)
        assertNull(check(mapOf(0 to ExitCheck(true,"HTTP")),smart=true).ok)
        assertTrue(check(dns=mapOf(card.id to ExitCheck(true,"DoH answered")),smart=true).ok!!)
    }
    @Test fun networkHandoffInvalidatesOldRouteAndSiteEvidenceAndDirectIp() {
        val before=AppRoutesState(phase=AppRoutesPhase.ON,health=mapOf(card.id to CardHealth(1,true,"verified",123)),
            siteHealth=mapOf(card.id to CardHealth(2,true,"verified",123)),directIp="192.0.2.1",traffic=mapOf(card.id to AppTraffic(1,2,3)))
        val state=AppRouteHealthRound.resetNetwork(before)
        assertNull(state.health.getValue(card.id).ok);assertEquals(0L,state.health.getValue(card.id).checkedAt)
        assertNull(state.siteHealth.getValue(card.id).ok);assertEquals("",state.directIp)
        assertEquals(before.phase,state.phase);assertEquals(before.traffic,state.traffic)
    }
}
