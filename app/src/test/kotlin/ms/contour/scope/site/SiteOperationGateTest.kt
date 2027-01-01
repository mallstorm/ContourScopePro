package ms.contour.scope.site

import ms.contour.scope.core.TaskCenter
import org.junit.Assert.*
import org.junit.Test

class SiteOperationGateTest {
    @Test fun delayedSiteAndPageSpeedNeverPublishIntoReplacementReports() {
        val audit = SiteOperationGate()
        val a = audit.begin("https://a.example")
        audit.cancel(a)
        val b = audit.begin("https://b.example")
        assertFalse(audit.current(a));assertFalse(a.claimSave());assertFalse(audit.finish(a))
        assertTrue(audit.current(b));assertTrue(b.claimSave());assertFalse(b.claimSave());assertTrue(audit.finish(b))
        val psi = SiteOperationGate()
        val before = psi.begin("https://a.example@1")
        val after = psi.begin("https://b.example@2")
        assertTrue(before.cancelled);assertFalse(psi.finish(before))
        val forced = psi.begin("https://b.example@2")
        assertFalse(psi.finish(after));assertTrue(psi.finish(forced))
    }

    @Test fun taskCancellationWaitsForExactWorkerAndDoesNotCancelAnother() {
        var cancelled = 0
        val a = TaskCenter.start(TaskCenter.Kind.SITE_AUDIT,"A") { cancelled++ }
        val b = TaskCenter.start(TaskCenter.Kind.CRAWL,"B") { fail("incorrect cancel") }
        fun task(id:Long)=TaskCenter.tasks.value.single { it.id==id }
        try {
            TaskCenter.cancel(a);TaskCenter.cancel(a)
            assertEquals(1,cancelled)
            assertEquals(TaskCenter.State.CANCELLING,task(a).state)
            assertTrue(task(a).active);assertFalse(task(a).cancellable);assertEquals(0L,task(a).finishedAt)
            TaskCenter.progress(a,0.5f,"late progress")
            assertEquals("Останавливаю…",task(a).detail)
            assertEquals(TaskCenter.State.RUNNING,task(b).state)
            TaskCenter.clearFinished()
            assertTrue(task(a).active)
            TaskCenter.finish(a,TaskCenter.State.CANCELLED,"worker closed")
            assertTrue(TaskCenter.tasks.value.none { it.id == a })
            TaskCenter.finish(a,TaskCenter.State.DONE,"late completion")
            assertTrue(TaskCenter.tasks.value.none { it.id == a })
        } finally { TaskCenter.finish(a,TaskCenter.State.CANCELLED);TaskCenter.finish(b,TaskCenter.State.DONE) }
    }
    @Test fun userCancelledTaskIsNotKeptEvenWhenWorkerReturnsDone() {
        val id = TaskCenter.start(TaskCenter.Kind.UCE_SCAN,"scanner") {}
        TaskCenter.cancel(id)
        assertEquals(TaskCenter.State.CANCELLING,TaskCenter.tasks.value.single { it.id==id }.state)
        TaskCenter.finish(id,TaskCenter.State.DONE,"late success")
        assertTrue(TaskCenter.tasks.value.none { it.id==id })
    }
}
