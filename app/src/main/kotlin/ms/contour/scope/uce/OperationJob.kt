package ms.contour.scope.uce

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

/** One operation owns preparation and execution; cancellation never reaches another operation. */
internal class OperationJob(private val scope: CoroutineScope) {
    private var current: Job? = null
    val busy: Boolean @Synchronized get() = current != null

    @Synchronized
    fun start(onFinished: () -> Unit = {}, onAccepted: (Job) -> Unit = {}, onOutcome: (Throwable?) -> Unit = {}, block: suspend CoroutineScope.() -> Unit): Boolean {
        if (current != null) return false
        val task = scope.launch(start = CoroutineStart.LAZY, block = block)
        current = task
        onAccepted(task)
        task.invokeOnCompletion { cause ->
            synchronized(this) {
                if (current === task) {
                    current = null
                    try { onFinished() } finally { onOutcome(cause) }
                }
            }
        }
        task.start()
        return true
    }

    /** Retain the slot until finally/completion has cleaned up the operation's resources. */
    @Synchronized fun cancel() { current?.cancel() }
}

/** Even a fast/non-suspending preparation must not pass a cancelled job to execution. */
internal suspend fun <T> completePreparation(prepare: suspend () -> T): T {
    val prepared = prepare()
    currentCoroutineContext().ensureActive()
    return prepared
}
