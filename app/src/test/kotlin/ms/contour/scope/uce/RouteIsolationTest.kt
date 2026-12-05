package ms.contour.scope.uce

import ms.contour.scope.vpn.TunnelProxy
import org.junit.Assert.*
import org.junit.Test
import java.net.InetSocketAddress
import java.net.Proxy

class RouteIsolationTest {
    @Test fun uceRouteDoesNotBorrowAnUnrelatedAndroidVpn() {
        repeat(30) {
            assertTrue(RouteResolver.resolve(NetworkRoute.UCE_VPN, Traffic.HTTPS,
                RouteContext(vpnActive = true)) is RouteDecision.Refused)
        }
    }

    @Test fun uceRouteUsesItsLocalVerifiedExitForStreamTrafficOnly() {
        val context = RouteContext(vpnActive = false, uceVpnSocksPort = 12345)
        for (traffic in listOf(Traffic.HTTP, Traffic.HTTPS, Traffic.TCP)) {
            val answer = RouteResolver.resolve(NetworkRoute.UCE_VPN, traffic, context) as RouteDecision.Allowed
            assertEquals(Proxy.Type.SOCKS, answer.proxy?.type())
            assertEquals(12345, (answer.proxy?.address() as InetSocketAddress).port)
        }
        for (traffic in listOf(Traffic.DNS, Traffic.UDP, Traffic.MULTICAST)) {
            assertTrue(RouteResolver.resolve(NetworkRoute.UCE_VPN, traffic, context) is RouteDecision.Refused)
        }
    }

    @Test fun publicHostWithPrivateLookingPrefixDoesNotBypassTheRoute() {
        assertFalse(TunnelProxy.isLocalHost("fd.example"))
        assertFalse(TunnelProxy.isLocalHost("10.example"))
        assertTrue(TunnelProxy.isLocalHost("192.168.0.1"))
        assertTrue(TunnelProxy.isLocalHost("fd00::1"))
    }
}
