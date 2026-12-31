package ms.contour.scope.site

import kotlinx.coroutines.*
import ms.contour.scope.core.TaskCenter
import org.junit.Assert.*
import org.junit.Test

class TrackedTaskTest {
    @Test(timeout=10000) fun cancellingTrackedJobStaysActiveUntilNonCancellableCleanup() = runBlocking {
        val scope=CoroutineScope(SupervisorJob()+Dispatchers.Default)
        val started=CompletableDeferred<Unit>();val cleaning=CompletableDeferred<Unit>();val release=CompletableDeferred<Unit>()
        val task=TaskCenter.launchTracked(scope,TaskCenter.Kind.DPI_SEARCH,"owned test") {
            started.complete(Unit)
            try { awaitCancellation() } finally {
                withContext(NonCancellable) { cleaning.complete(Unit); release.await() }
            }
        }
        try {
            started.await()
            task.cancel()
            cleaning.await()
            assertEquals(TaskCenter.State.CANCELLING,TaskCenter.tasks.value.single{it.id==task.id}.state)
            release.complete(Unit);task.job.join()
            assertEquals(TaskCenter.State.CANCELLED,TaskCenter.tasks.value.single{it.id==task.id}.state)
        } finally { release.complete(Unit);scope.cancel() }
    }

    @Test(timeout=10000) fun exactCompletionAndFailureAndPreCancelledScope() = runBlocking {
        val scope=CoroutineScope(SupervisorJob()+Dispatchers.Default)
        try {
            val failed=TaskCenter.launchTracked(scope,TaskCenter.Kind.SPEED,"fixture"){it.failed("no response")}
            val good=TaskCenter.launchTracked(scope,TaskCenter.Kind.KEY_SCAN,"fixture"){it.done("verified output")}
            failed.job.join();good.job.join()
            assertEquals(TaskCenter.State.FAILED,TaskCenter.tasks.value.single{it.id==failed.id}.state)
            assertEquals("verified output",TaskCenter.tasks.value.single{it.id==good.id}.detail)
            scope.cancel()
            val cancelled=TaskCenter.launchTracked(scope,TaskCenter.Kind.UCE_SCAN,"fixture"){fail("must not run")}
            cancelled.job.join()
            assertEquals(TaskCenter.State.CANCELLED,TaskCenter.tasks.value.single{it.id==cancelled.id}.state)
        } finally { scope.cancel() }
    }
}
