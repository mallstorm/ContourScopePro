package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

class AppApplyLatencyTest {
    @Test fun returningToCardsNeverTreatsPendingFingerprintsAsAChange() {
        assertFalse(AppRoutePresentation.hasChanges(null, "applied", "dns", null))
        assertFalse(AppRoutePresentation.hasChanges("applied", "applied", "dns", ""))
        assertFalse(AppRoutePresentation.hasChanges("applied", "applied", "dns", "dns"))
        assertTrue(AppRoutePresentation.hasChanges("edited", "applied", "dns", null))
        assertTrue(AppRoutePresentation.hasChanges(null, "applied", "dns", "changed-dns"))
    }

    @Test fun slowProbesAndReservesShareOneDeadlineAndNeverBecomeFalseResults() {
        val blocked = CountDownLatch(1)
        val finishedFast = CountDownLatch(1)
        val checks = AppPreflight.StartupChecks(3, 600L) { id ->
            when (id) {
                1L -> { finishedFast.countDown(); true }
                2L -> false
                else -> { blocked.await(10, TimeUnit.SECONDS); true }
            }
        }
        try {
            val start = System.nanoTime()
            val results = checks.check(listOf(1L,2L,3L,4L))
            assertTrue(finishedFast.await(1, TimeUnit.SECONDS))
            assertEquals(mapOf(1L to true, 2L to false),results)
            assertTrue(checks.check(listOf(5L,6L)).isEmpty())
            assertTrue("apply deadline should not wait for blocked sockets",
                TimeUnit.NANOSECONDS.toMillis(System.nanoTime()-start) < 3000)
        } finally {
            blocked.countDown()
            checks.close()
        }
    }

    @Test fun confirmedReserveCanBeCheckedBeforeBudgetExpires() {
        val checks = AppPreflight.StartupChecks(1, 2000L) { it == 12L }
        try {
            assertEquals(mapOf(11L to false), checks.check(listOf(11L)))
            assertEquals(mapOf(12L to true), checks.check(listOf(12L)))
        } finally { checks.close() }
    }
}
