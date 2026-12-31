package ms.contour.scope.vpn

import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test

class RotationReceiptTest {
    @Test fun dispatchAloneNeverCompletesAndOnlyTheMatchingServiceReceiptCanCommit() = runBlocking {
        val queue = RotationReceipt()
        val ticket = requireNotNull(queue.open("old", "candidate"))
        assertNull(queue.open("old", "another"))
        assertFalse(ticket.result.isCompleted)
        assertTrue(queue.matches(ticket.id, "old", "candidate"))
        assertFalse(queue.matches(ticket.id, "other", "candidate"))
        var commits = 0
        assertFalse(queue.finish(ticket.id + 1, RotationReceipt.Result(true, "old receipt")) { commits++ })
        assertEquals(0, commits)
        assertFalse(ticket.result.isCompleted)
        assertTrue(queue.finish(ticket.id, RotationReceipt.Result(true, "verified")) { commits++ })
        assertEquals(1, commits)
        assertTrue(ticket.result.await().verified)
        assertFalse(queue.matches(ticket.id, "old", "candidate"))
    }

    @Test fun expiredReceiptCannotCommitOrConfirmTheNextRotation() = runBlocking {
        val queue = RotationReceipt()
        val expired = requireNotNull(queue.open("old", "candidate"))
        queue.discard(expired.id)
        assertTrue(expired.result.isCancelled)
        val next = requireNotNull(queue.open("old", "other"))
        assertFalse(queue.finish(expired.id, RotationReceipt.Result(true, "stale")) { error("stale commit") })
        assertFalse(next.result.isCompleted)
        assertTrue(queue.finish(next.id, RotationReceipt.Result(false, "rolled back")))
        assertFalse(next.result.await().verified)
    }

    @Test fun controlTargetsCannotUseDirectOrOverriddenDestinations() {
        assertArrayEquals(arrayOf("www.gstatic.com", "cp.cloudflare.com"), rotationControlTargets(emptyList(), emptyList()))
        assertArrayEquals(arrayOf("cp.cloudflare.com"), rotationControlTargets(listOf("HTTPS://*.GSTATIC.COM/"), emptyList()))
        assertArrayEquals(arrayOf("www.gstatic.com"), rotationControlTargets(emptyList(), listOf("cp.cloudflare.com.")))
        assertArrayEquals(emptyArray<String>(), rotationControlTargets(listOf("gstatic.com"), listOf("cp.cloudflare.com")))
        assertArrayEquals(arrayOf("www.gstatic.com", "cp.cloudflare.com"), rotationControlTargets(listOf("notgstatic.com", "not.one.one.one"), emptyList()))
    }
}
