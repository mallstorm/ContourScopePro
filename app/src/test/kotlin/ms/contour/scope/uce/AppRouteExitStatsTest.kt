package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class AppRouteExitStatsTest {
    @Test fun oneActualExitSampleForSharedCardsAndWarpTotals() {
        val calls=mutableListOf<String>()
        val result=AppRouteExitStats.collect(mapOf("warp" to listOf("telegram","instagram"),"dpi" to listOf("youtube")),setOf("warp")) {
            calls += it
            if(it=="warp") 11L to 22L else 2L to 4L
        }
        assertEquals(listOf("warp","dpi"),calls)
        assertEquals(11L to 22L,result.cards["telegram"])
        assertEquals(result.cards["telegram"],result.cards["instagram"])
        assertEquals(mapOf("warp" to (11L to 22L)),result.warp)
    }
}
