package ms.contour.scope.uce

import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import java.io.File
import org.junit.Assert.*
import org.junit.Test

class OperationJobTest {
    @Test fun stopDuringPreparationDoesNotStartWork() = runBlocking {
        repeat(30) {
            val root = SupervisorJob()
            val operation = OperationJob(CoroutineScope(root + Dispatchers.Default))
            val entered = CompletableDeferred<Unit>()
            val finished = CompletableDeferred<Unit>()
            val preparation = java.util.concurrent.CountDownLatch(1)
            val actualWork = AtomicInteger()
            assertTrue(operation.start(onFinished = { finished.complete(Unit) }) {
                completePreparation {
                    entered.complete(Unit)
                    // Model a blocking preparation which returns normally after cancellation.
                    check(preparation.await(3, java.util.concurrent.TimeUnit.SECONDS))
                }
                actualWork.incrementAndGet()
            })
            try {
                withTimeout(3000) { entered.await() }
                assertTrue(operation.busy)
                operation.cancel()
            } finally {
                preparation.countDown()
            }
            withTimeout(3000) { finished.await() }
            assertEquals(0, actualWork.get())
            assertFalse(operation.busy)
            root.cancel()
        }
    }

    @Test fun stopOneOperationLeavesOtherJobRunning() = runBlocking {
        val root = SupervisorJob()
        val scope = CoroutineScope(root + Dispatchers.Default)
        val first = OperationJob(scope); val second = OperationJob(scope)
        val firstReady = CompletableDeferred<Unit>(); val secondReady = CompletableDeferred<Unit>()
        val stopped = CompletableDeferred<Unit>(); val secondStopped = CompletableDeferred<Unit>()
        first.start(onFinished = { stopped.complete(Unit) }) { firstReady.complete(Unit); awaitCancellation() }
        second.start(onFinished = { secondStopped.complete(Unit) }) { secondReady.complete(Unit); awaitCancellation() }
        withTimeout(3000) { firstReady.await(); secondReady.await() }
        first.cancel()
        withTimeout(3000) { stopped.await() }
        assertTrue(second.busy)
        assertFalse(secondStopped.isCompleted)
        second.cancel()
        withTimeout(3000) { secondStopped.await() }
        root.cancel()
    }

    @Test fun replacementWaitsForPreviousCleanup() = runBlocking {
        val root = SupervisorJob()
        val operation = OperationJob(CoroutineScope(root + Dispatchers.Default))
        val started = CompletableDeferred<Unit>(); val cleanup = CompletableDeferred<Unit>()
        val cleaned = CompletableDeferred<Unit>(); val nextFinished = CompletableDeferred<Unit>()
        assertTrue(operation.start(onFinished = { cleaned.complete(Unit) }) {
            try { started.complete(Unit); awaitCancellation() }
            finally { withContext(NonCancellable) { cleanup.await() } }
        })
        withTimeout(3000) { started.await() }
        operation.cancel()
        assertFalse(operation.start {})
        cleanup.complete(Unit)
        withTimeout(3000) { cleaned.await() }
        assertTrue(operation.start(onFinished = { nextFinished.complete(Unit) }) {})
        withTimeout(3000) { nextFinished.await() }
        assertFalse(operation.busy)
        root.cancel()
    }

    @Test fun alreadyCancelledScopeDoesNotLeaveBusySlot() {
        val root = Job().apply { cancel() }
        val operation = OperationJob(CoroutineScope(root + Dispatchers.Default))
        var completed = 0
        assertTrue(operation.start(onFinished = { completed++ }) { error("must not run") })
        assertEquals(1, completed)
        assertFalse(operation.busy)
    }

    @Test fun validatorsHaveNoProcessWideCancellation() {
        val root = File("src/main/kotlin/ms/contour/scope")
        assertFalse(File(root, "keys/SingBoxValidator.kt").readText().contains("fun cancel("))
        for (file in listOf("keys/KeyHubScreen.kt", "uce/UceEngine.kt"))
            assertFalse(File(root, file).readText().contains("SingBoxValidator.cancel("))
        for (file in listOf("keys/KeyPipeline.kt", "keys/KeyHubScreen.kt"))
            assertTrue(File(root, file).readText().contains("runInterruptible(Dispatchers.IO) { SingBoxValidator.check("))
    }

    @Test fun notificationStopsOnlyNamedOperation() {
        assertEquals(UceStopAction(scan = true), UceStopAction.decode(UceStopAction.STOP_SCAN))
        assertEquals(UceStopAction(connection = true), UceStopAction.decode(UceStopAction.STOP_CONNECTION))
        assertEquals(UceStopAction(true, true), UceStopAction.decode("ms.contour.scope.uce.STOP"))
        assertEquals(UceStopAction(), UceStopAction.decode(null))
    }
}
