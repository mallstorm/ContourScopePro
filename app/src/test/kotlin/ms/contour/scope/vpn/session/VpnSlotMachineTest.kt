package ms.contour.scope.vpn.session

import ms.contour.scope.HostsVpnService
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class VpnSlotMachineTest {
    private var now = 100L
    private fun machine() = VpnSlotMachine { now }
    private fun active(owner: VpnOwner) = machine().also { it.request(owner); it.report(owner, VpnPhase.ACTIVE) }

    @Test fun everyTransitionBetweenOwners() {
        for (from in VpnOwner.values()) for (to in VpnOwner.values()) {
            val m = active(from)
            val d = m.request(to)
            val foreign = from.family != to.family
            if (foreign && to == VpnOwner.APP_ROUTES) {
                assertFalse("$from -> $to", d.accepted)
                assertEquals(from, m.slot.owner); assertEquals(VpnPhase.ACTIVE, m.slot.phase)
            } else {
                assertTrue("$from -> $to", d.accepted)
                assertEquals(if (foreign) from.family else null, d.release)
                assertEquals(to, m.slot.owner); assertEquals(VpnPhase.SWITCHING, m.slot.phase)
            }
        }
    }

    @Test fun automaticStartNeverDisplacesForeignSession() {
        for (phase in listOf(VpnPhase.STARTING, VpnPhase.ACTIVE, VpnPhase.SWITCHING, VpnPhase.BLOCKED, VpnPhase.STOPPING)) {
            val m = active(VpnOwner.HOSTS_XRAY); m.report(VpnOwner.HOSTS_XRAY, phase)
            assertFalse("$phase", m.request(VpnOwner.DPI_VPN, VpnOrigin.AUTOMATIC).accepted)
            assertEquals(phase, m.slot.phase)
        }
        assertTrue(machine().request(VpnOwner.DPI_VPN, VpnOrigin.AUTOMATIC).accepted)
    }

    @Test fun startThenStop() {
        val m = machine()
        m.request(VpnOwner.HOSTS_BASIC); assertEquals(VpnPhase.STARTING, m.slot.phase)
        m.stopping(VpnFamily.HOSTS); assertEquals(VpnPhase.STOPPING, m.slot.phase)
        m.report(VpnOwner.HOSTS_BASIC, VpnPhase.IDLE)
        assertNull(m.slot.owner); assertEquals(VpnPhase.IDLE, m.slot.phase)
    }

    @Test fun secondStartGetsNewRequestAndLateReplyOfDisplacedOwnerIsIgnored() {
        val m = machine()
        val first = m.request(VpnOwner.HOSTS_XRAY).request
        val second = m.request(VpnOwner.DPI_VPN).request
        assertTrue(second > first)
        for (late in VpnPhase.values()) assertFalse("$late", m.report(VpnOwner.HOSTS_XRAY, late))
        assertEquals(VpnOwner.DPI_VPN, m.slot.owner)
    }

    @Test fun blockedStaysUntilOwnerSaysOtherwise() {
        val m = active(VpnOwner.APP_ROUTES)
        m.report(VpnOwner.APP_ROUTES, VpnPhase.BLOCKED, "ядро остановилось")
        assertFalse(m.report(VpnOwner.DPI_VPN, VpnPhase.ERROR))
        assertFalse(m.request(VpnOwner.DPI_VPN, VpnOrigin.AUTOMATIC).accepted)
        assertEquals(VpnPhase.BLOCKED, m.slot.phase); assertEquals("ядро остановилось", m.slot.reason)
    }

    @Test fun startErrorFreesSlot() {
        val m = machine(); m.request(VpnOwner.DPI_VPN)
        m.report(VpnOwner.DPI_VPN, VpnPhase.ERROR, "нет интерфейса")
        assertEquals(VpnPhase.ERROR, m.slot.phase)
        assertTrue(m.request(VpnOwner.APP_ROUTES).accepted)
    }

    @Test fun revokeReportsIdle() {
        val m = active(VpnOwner.HOSTS_SINGBOX)
        assertTrue(m.report(VpnOwner.HOSTS_SINGBOX, VpnPhase.IDLE, "VPN отозван системой"))
        assertEquals(VpnPhase.IDLE, m.slot.phase)
    }

    @Test fun appRoutesMayFollowStoppingVpn() {
        val m = active(VpnOwner.HOSTS_BASIC); m.stopping(VpnFamily.HOSTS)
        assertTrue(m.request(VpnOwner.APP_ROUTES).accepted)
    }

    @Test fun consent() {
        val m = machine(); m.awaitConsent(VpnOwner.APP_ROUTES)
        assertEquals(VpnPhase.AWAITING_CONSENT, m.slot.phase)
        m.consentDenied(VpnOwner.APP_ROUTES)
        assertEquals(VpnPhase.IDLE, m.slot.phase)
        val busy = active(VpnOwner.HOSTS_XRAY); busy.awaitConsent(VpnOwner.DPI_VPN)
        assertEquals(VpnOwner.HOSTS_XRAY, busy.slot.owner)
    }

    @Test fun restartedServiceAdoptsFreeSlot() {
        val m = machine()
        assertFalse(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.IDLE))
        assertTrue(m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE))
        assertEquals(VpnOwner.HOSTS_XRAY, m.slot.owner)
    }

    @Test fun modeChangeKeepsFamilyAndStartTime() {
        val m = active(VpnOwner.HOSTS_XRAY)
        now = 500; m.report(VpnOwner.HOSTS_XRAY, VpnPhase.ACTIVE); assertEquals(100L, m.slot.since)
        m.report(VpnOwner.HOSTS_BASIC, VpnPhase.ACTIVE); assertEquals(500L, m.slot.since)
    }

    @Test fun hostsLifecycleMapping() {
        val map = VpnSessionManager::hostsPhase
        assertEquals(VpnPhase.BLOCKED, map(HostsVpnService.STATE_ERROR, true))
        assertEquals(VpnPhase.ERROR, map(HostsVpnService.STATE_ERROR, false))
        assertEquals(VpnPhase.SWITCHING, map(HostsVpnService.STATE_OFF, true))
        assertEquals(VpnPhase.SWITCHING, map(HostsVpnService.STATE_STARTING, true))
        assertEquals(VpnPhase.IDLE, map(HostsVpnService.STATE_OFF, false))
    }
}
