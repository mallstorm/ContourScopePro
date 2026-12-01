package ms.contour.scope.vpn.session

import ms.contour.scope.HostsVpnService
import ms.contour.scope.design.ThemePrefs
import ms.contour.scope.dpi.DpiService
import ms.contour.scope.dpi.DpiVpnService
import ms.contour.scope.uce.AppRouteService
import org.junit.Assert.assertEquals
import org.junit.Test

class VpnContractTest {
    @Test fun namesMatchExecutors() {
        assertEquals(HostsVpnService::class.java.name, VpnContract.HOSTS_SERVICE)
        assertEquals(AppRouteService::class.java.name, VpnContract.APP_ROUTES_SERVICE)
        assertEquals(DpiVpnService::class.java.name, VpnContract.DPI_VPN_SERVICE)
        assertEquals(DpiService::class.java.name, VpnContract.DPI_PROXY_SERVICE)
        assertEquals(HostsVpnService.ACTION_START, VpnContract.HOSTS_START)
        assertEquals(HostsVpnService.ACTION_STOP, VpnContract.HOSTS_STOP)
        assertEquals(HostsVpnService.ACTION_RELOAD, VpnContract.HOSTS_RELOAD)
        assertEquals(HostsVpnService.EXTRA_MODE, VpnContract.HOSTS_MODE)
        assertEquals(HostsVpnService.EXTRA_SINGBOX_ID, VpnContract.HOSTS_SINGBOX_ID)
        assertEquals(HostsVpnService.EXTRA_FILTER, "filter")
        assertEquals(HostsVpnService.PREFS, VpnContract.HOSTS_PREFS)
        assertEquals(HostsVpnService.KEY_STATE, VpnContract.HOSTS_STATE_KEY)
        assertEquals(HostsVpnService.MODE_XRAY, "XRAY")
        assertEquals(HostsVpnService.MODE_SINGBOX, "SINGBOX")
        assertEquals(listOf("STARTING", "ACTIVE", "STOPPING", "ERROR"),
            listOf(HostsVpnService.STATE_STARTING, HostsVpnService.STATE_ACTIVE, HostsVpnService.STATE_STOPPING, HostsVpnService.STATE_ERROR))
        assertEquals(AppRouteService.ACTION_START, VpnContract.APP_ROUTES_START)
        assertEquals(AppRouteService.ACTION_STOP, VpnContract.APP_ROUTES_STOP)
        assertEquals(DpiService.ACTION_START, VpnContract.DPI_START)
        assertEquals(DpiService.ACTION_STOP, VpnContract.DPI_STOP)
        assertEquals(ms.contour.scope.SettingsStore.PREFS, ThemePrefs.PREFS)
    }
}
