package ms.contour.scope.vpn

import org.junit.Assert.*
import org.junit.Test

class GeneralVpnPresentationTest {
    @Test fun autoRetryRequiresExactStillFailedXrayTicketAndExplicitIntent() {
        val owner=ms.contour.scope.vpn.session.VpnOwner.HOSTS_XRAY
        val failed=ms.contour.scope.vpn.session.VpnSlot(owner,ms.contour.scope.vpn.session.VpnPhase.ERROR,request=17)
        assertTrue(GeneralVpnPresentation.canRetryFailedSession(17,failed))
        assertTrue(GeneralVpnPresentation.canRetryFailedSession(17,failed.copy(phase=ms.contour.scope.vpn.session.VpnPhase.BLOCKED)))
        assertFalse(GeneralVpnPresentation.canRetryFailedSession(0,failed))
        assertFalse(GeneralVpnPresentation.canRetryFailedSession(16,failed))
        assertFalse(GeneralVpnPresentation.canRetryFailedSession(17,failed.copy(phase=ms.contour.scope.vpn.session.VpnPhase.STOPPING)))
        assertFalse(GeneralVpnPresentation.canRetryFailedSession(17,failed.copy(owner=ms.contour.scope.vpn.session.VpnOwner.APP_ROUTES)))
    }

    @Test fun identicalHotSwitchReceiptIsShownOnceButOtherNotesRemainVisible() {
        val receipt="Смена Xray подтверждена: Россия · контрольный HTTPS через выбранный выход 516 мс"
        assertNull(GeneralVpnPresentation.distinctNote(receipt,receipt))
        assertNull(GeneralVpnPresentation.distinctNote(receipt," "+receipt+" "))
        assertNull(GeneralVpnPresentation.distinctNote(receipt,""))
        assertEquals("Сервер недоступен",GeneralVpnPresentation.distinctNote(receipt,"Сервер недоступен"))
        assertEquals(receipt,GeneralVpnPresentation.distinctNote("",receipt))
    }

    private val all=listOf(
        GeneralVpnProfile("active","Active","VLESS","203.0.113.1:443",ping=80,running=true,source=true),
        GeneralVpnProfile("manual","Manual","VMESS","192.0.2.1:443",ping=20,favorite=true),
        GeneralVpnProfile("failed","Failed","TROJAN","fail.example:443",ping=-1,source=true))
    @Test fun gridDimensionsAndDefaultRangeAreStable() {
        assertEquals(56,GeneralVpnPresentation.height(1))
        assertEquals(64,GeneralVpnPresentation.height(2))
        assertEquals(55,GeneralVpnPresentation.height(3))
        assertEquals(1,GeneralVpnPresentation.columns(0));assertEquals(3,GeneralVpnPresentation.columns(4))
    }
    @Test fun searchFilterFavoritesAndClearReturnRealListPinnedActualNotSelected() {
        fun show(q:String="",f:GeneralVpnFilter=GeneralVpnFilter.ALL,fav:Boolean=false)=
            GeneralVpnPresentation.visible(all,q,f,fav,GeneralVpnSort.PING)
        assertEquals(listOf("active","manual","failed"),show().map{it.id})
        assertEquals(listOf("manual"),show("192.0.2").map{it.id})
        assertEquals(listOf("active","failed"),show(f=GeneralVpnFilter.SUBSCRIPTIONS).map{it.id})
        assertEquals(listOf("manual"),show(f=GeneralVpnFilter.MANUAL).map{it.id})
        assertEquals(listOf("manual"),show(fav=true).map{it.id})
        assertEquals(3,show("").size);assertTrue(show("no-match").isEmpty())
    }
    @Test fun guardedSelectionDistinguishesRunningModesAndLoading() {
        assertTrue(GeneralVpnPresentation.canSelect(false,false,false,false,false))
        assertTrue(GeneralVpnPresentation.canSelect(false,false,false,true,true))
        assertFalse(GeneralVpnPresentation.canSelect(false,false,false,true,false))
        assertFalse(GeneralVpnPresentation.canSelect(true,false,false,false,false))
        assertFalse(GeneralVpnPresentation.canSelect(false,true,false,false,false))
        assertFalse(GeneralVpnPresentation.canSelect(false,false,true,false,false))
        val selected=all[1].copy(selected=true,running=false)
        assertTrue(selected.selected);assertFalse(selected.running)
    }
    @Test fun masksAndFlagsDoNotPretendToGeolocate() {
        assertEquals("203.0.•••:443",GeneralVpnPresentation.masked("203.0.113.44:443"))
        assertEquals("◉",GeneralVpnPresentation.flag("Netherlands 01"))
        assertEquals("🇳🇱",GeneralVpnPresentation.flag("🇳🇱 Profile"))
        assertEquals("—",GeneralVpnPresentation.rate(-1))
        assertEquals("1.0 МБ/с",GeneralVpnPresentation.rate(1024L*1024))
        assertEquals("00:01:02",GeneralVpnPresentation.duration(62000))
    }

    @Test fun approvedDensityIsPreservedAtNormalScaleButLargeTextGetsSpace() {
        assertEquals(3,GeneralVpnPresentation.responsiveColumns(3,360,1f))
        assertEquals(2,GeneralVpnPresentation.responsiveColumns(3,360,1.3f))
        assertEquals(1,GeneralVpnPresentation.responsiveColumns(3,360,1.8f))
        assertEquals(1,GeneralVpnPresentation.responsiveColumns(3,280,1f))
        assertEquals(55,GeneralVpnPresentation.responsiveHeight(3,1f))
        assertEquals(101,GeneralVpnPresentation.responsiveHeight(1,1.8f))
    }

}
