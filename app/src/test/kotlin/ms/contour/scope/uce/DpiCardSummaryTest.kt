package ms.contour.scope.uce

import ms.contour.scope.dpi.DpiPhase
import org.junit.Assert.*
import org.junit.Test

class DpiCardSummaryTest {
    private val local = LinkParser.parse("socks5://127.0.0.1:1080", "t", true)!!.copy(id = 1)
    private val route = AppRoute("com.google.android.youtube", "YouTube", serverId = 1L)
    @Test fun activeDpiShowsMechanismNotJustProtocol() {
        val dpi = DpiCardStatus(1080, 1080, DpiPhase.RUNNING)
        assertEquals("Локальный DPI · SOCKS5", cardSummary(route, local, null, false, dpi).first)
        assertEquals("Локальный DPI · применить", cardSummary(route, local, null, true, dpi).first)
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
