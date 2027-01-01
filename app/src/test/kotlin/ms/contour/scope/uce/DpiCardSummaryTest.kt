package ms.contour.scope.uce

import ms.contour.scope.dpi.DpiPhase
import org.junit.Assert.*
import org.junit.Test
import android.app.Application
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class DpiCardSummaryTest {
    private val local = LinkParser.parse("socks5://127.0.0.1:1080", "t", true)!!.copy(id = 1)
    private val route = AppRoute("com.google.android.youtube", "YouTube", serverId = 1L)
    @Test fun activeDpiShowsMechanismNotJustProtocol() {
        val dpi = DpiCardStatus(1080, 1080, DpiPhase.RUNNING)
        assertEquals("Локальный DPI · SOCKS5", cardSummary(route, local, null, false, dpi).first)
        assertEquals("Локальный DPI · применить", cardSummary(route, local, null, true, dpi).first)
    }
    @Test fun draftOffDoesNotClaimAppliedRouteIsOffAndLocalDpiIsExplicit() {
        val active = route.copy(serverId = 5L, reserve = listOf(6L), autoReserve = true, record = true)
        val disabled = active.copy(enabled = false)
        assertTrue(AppRoutePresentation.cardPending(disabled, active, true))
        assertFalse(AppRoutePresentation.cardPending(disabled, null, true))
        assertFalse(AppRoutePresentation.cardPending(disabled, active, false))
        assertEquals("Выключение · применить", cardSummary(disabled, null, null, true).first)
        val selected = disabled.withLocalDpi(local.id)
        assertTrue(selected.enabled)
        assertTrue(selected.record)
        assertFalse(selected.autoReserve)
        assertEquals(listOf(local.id), selected.chain())
        assertTrue(AppRoutePresentation.cardPending(selected, active, true))
        assertFalse(AppRoutePresentation.cardPending(selected, selected, true))
        val outbound = AppRouteConfig.outbound(local, java.net.InetAddress.getByName("127.0.0.1"))
        assertEquals("socks",outbound.getString("protocol"))
        val proxy = outbound.getJSONObject("settings").getJSONArray("servers").getJSONObject(0)
        assertEquals("127.0.0.1",proxy.getString("address"))
        assertEquals(1080,proxy.getInt("port"))
        assertEquals(1080,DpiCardStatus(1080,1080,DpiPhase.RUNNING).availablePort() ?: -1)
        assertNull(DpiCardStatus(1080,1080,DpiPhase.ERROR).availablePort())
    }
    @Test fun rememberedPortDoesNotClaimDpiIsRunning() {
        assertEquals("Локальный DPI · выключен", cardSummary(route, local, null, false, DpiCardStatus(1080)).first)
        assertEquals("Локальный DPI · ошибка", cardSummary(route, local, null, false,
            DpiCardStatus(1080, 1080, DpiPhase.ERROR)).first)
    }
    @Test fun arbitraryLoopbackAndRemoteSocksAreNotCalledDpi() {
        assertEquals("Локальный SOCKS5 · 1080", cardSummary(route, local, null, false).first)
        val remote = LinkParser.parse("socks5://203.0.113.1:1080", "t", true)!!.copy(id = 1)
        assertFalse(cardSummary(route, remote, null, false, DpiCardStatus(1080)).first.contains("DPI"))
        assertEquals("Выключена", cardSummary(route.copy(enabled = false), local, null, false,
            DpiCardStatus(1080, 1080, DpiPhase.RUNNING)).first)
    }
}
