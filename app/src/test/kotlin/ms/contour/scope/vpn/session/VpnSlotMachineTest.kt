package ms.contour.scope.vpn.session

import org.junit.Assert.*
import org.junit.Test

class VpnSlotMachineTest {
    private fun active(owner: VpnOwner) = VpnSlotMachine { 100 }.also {
        val d = it.request(owner); assertTrue(it.report(owner, VpnPhase.ACTIVE, request = d.request))
    }
    @Test fun foreignOwnerMustWaitForAcknowledgedStop() {
        for (from in VpnOwner.values()) for (to in VpnOwner.values()) {
            val m = active(from)
            val d = m.request(to)
            assertEquals(from == to, d.accepted)
            assertEquals(from, m.slot.owner)
            m.stopping(from.family)
            assertFalse(m.request(to).accepted)
            assertTrue(m.report(from, VpnPhase.IDLE, request = m.slot.request))
            assertTrue(m.request(to).accepted)
        }
    }
    @Test fun automaticStartNeverReplacesAnyLiveSession() {
        for (owner in VpnOwner.values()) for (to in VpnOwner.values()) {
            val m = active(owner)
            assertFalse(m.request(to, VpnOrigin.AUTOMATIC).accepted)
            assertEquals(owner, m.slot.owner)
        }
    }
    @Test fun oldSameFamilyTicketCannotClearOrResurrectSession() {
        val m = active(VpnOwner.HOSTS_XRAY)
        val old = m.slot.request
        m.stopping(VpnFamily.HOSTS)
        assertTrue(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.IDLE, request = old))
        assertFalse(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE, request = old))
        val next = m.request(VpnOwner.HOSTS_SINGBOX).request
        assertTrue(next > old)
        assertTrue(m.report(VpnOwner.HOSTS_SINGBOX, VpnPhase.ACTIVE, request = next))
        assertFalse(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.IDLE, request = old))
        assertEquals(VpnOwner.HOSTS_SINGBOX, m.slot.owner)
    }
    @Test fun stoppedStartupCannotBecomeActive() {
        val m = VpnSlotMachine()
        val id = m.request(VpnOwner.DPI_VPN).request
        m.stopping(VpnFamily.DPI)
        assertFalse(m.report(VpnOwner.DPI_VPN, VpnPhase.ACTIVE, request = id))
        assertEquals(VpnPhase.STOPPING, m.slot.phase)
    }
    @Test fun blockedCannotBeReplacedAndFailureFreesSlot() {
        val m = active(VpnOwner.APP_ROUTES)
        m.report(VpnOwner.APP_ROUTES, VpnPhase.BLOCKED, request = m.slot.request)
        assertFalse(m.request(VpnOwner.DPI_VPN).accepted)
        m.report(VpnOwner.APP_ROUTES, VpnPhase.ERROR, request = m.slot.request)
        assertTrue(m.request(VpnOwner.DPI_VPN).accepted)
    }
    @Test fun consentDoesNotReplaceAnActiveSession() {
        val m = active(VpnOwner.HOSTS_XRAY)
        m.awaitConsent(VpnOwner.DPI_VPN)
        m.consentDenied(VpnOwner.DPI_VPN)
        assertEquals(VpnOwner.HOSTS_XRAY, m.slot.owner)
        val blank = VpnSlotMachine()
        blank.awaitConsent(VpnOwner.APP_ROUTES)
        blank.consentDenied(VpnOwner.APP_ROUTES)
        assertEquals(VpnPhase.IDLE, blank.slot.phase)
    }
    @Test fun applyingSameOwnerKeepsTicketAndTimestamp() {
        val m = active(VpnOwner.HOSTS_XRAY)
        val old = m.slot
        val d = m.request(VpnOwner.HOSTS_XRAY)
        assertEquals(old.request, d.request); assertEquals(old.since, m.slot.since)
    }
    @Test fun lateActiveAfterErrorIsRejected() {
        val m = active(VpnOwner.DPI_VPN)
        val id = m.slot.request
        assertTrue(m.report(VpnOwner.DPI_VPN, VpnPhase.ERROR, request = id))
        assertFalse(m.report(VpnOwner.DPI_VPN, VpnPhase.ACTIVE, request = id))
        assertEquals(VpnPhase.ERROR, m.slot.phase)
    }
    @Test fun unissuedReportCannotCreateOwnership() {
        assertFalse(VpnSlotMachine().report(VpnOwner.APP_ROUTES, VpnPhase.ACTIVE, request = 1))
    }
}
