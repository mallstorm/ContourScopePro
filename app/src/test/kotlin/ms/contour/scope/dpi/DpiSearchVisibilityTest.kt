package ms.contour.scope.dpi

import ms.contour.scope.vpn.session.VpnOwner
import ms.contour.scope.vpn.session.VpnPhase
import ms.contour.scope.vpn.session.VpnSlot
import org.junit.Assert.*
import org.junit.Test

class DpiSearchVisibilityTest {
    private val fail = StrategyScore("-s1",0,6,0,false,false,listOf("www.apple.com — TLS: тайм-аут"),"Контроль не пройден")
    private val empty = StrategyScore("-s2",0,6,0,true,false)
    private val good = StrategyScore("-s3",5,6,80,true,false)

    @Test fun allFailuresStayVisibleButNeverBecomeRecommendations() {
        val ledger = DpiSearchLedger()
        ledger.record(fail)
        assertEquals(listOf(fail), ledger.snapshot())
        assertEquals(1, ledger.progress(SearchProgress()).checked)
        assertTrue(DpiScoring.recommendations(ledger.snapshot()).isEmpty())
        ledger.record(empty)
        val progress = ledger.progress(SearchProgress(preExcluded = 8))
        assertEquals(2, progress.checked)
        assertEquals(1, progress.failedControl)
        assertEquals(1, progress.noTarget)
        assertEquals(0, progress.accepted)
        assertEquals(8,progress.preExcluded)
        assertEquals(listOf(empty,fail),ledger.snapshot())
        assertTrue(DpiScoring.recommendations(ledger.snapshot()).isEmpty())
    }

    @Test fun aFullFailureRetiresQuickSuccessWithoutDuplicatingTheRow() {
        val ledger = DpiSearchLedger()
        ledger.record(good)
        assertEquals(listOf(good),DpiScoring.recommendations(ledger.snapshot()))
        ledger.record(good.copy(ok=0,controlOk=false,full=true))
        assertEquals(1,ledger.snapshot().size)
        assertEquals(1,ledger.progress(SearchProgress()).failedControl)
        assertTrue(DpiScoring.recommendations(ledger.snapshot()).isEmpty())
    }

    @Test fun onlyStableActualPhysicalPathMayScanWithoutReplacingOwnVpn() {
        assertNull(DpiScanPath.from("", VpnSlot()))
        val active = VpnSlot(VpnOwner.APP_ROUTES,VpnPhase.ACTIVE,request=9)
        assertNull(DpiScanPath.from("",active))
        assertNull(DpiScanPath.from("wifi",active.copy(phase=VpnPhase.SWITCHING)))
        assertNull(DpiScanPath.from("wifi",active.copy(phase=VpnPhase.STOPPING)))
        val path = DpiScanPath.from("wifi",active)!!
        assertTrue(path.ownVpn)
        assertNotEquals(path,DpiScanPath.from("mobile",active))
        assertNotEquals(path,DpiScanPath.from("wifi",active.copy(request=10)))
        assertFalse(DpiScanPath.from("wifi",VpnSlot())!!.ownVpn)
        val passed = good.copy(qualified=true,full=true,rounds=2)
        assertNull(DpiScoring.bestForAuto(SearchProgress(network="wifi",verified=true,finished=true,ownVpn=true),
            "wifi",false,listOf(passed)))
    }
}
