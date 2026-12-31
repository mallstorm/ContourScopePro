package ms.contour.scope.site

import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

/** The old request may still finish its bounded blocking IO; it must never publish into a new request. */
internal class SiteOperationGate {
    class Ticket(val target: String) {
        private val cancelledFlag = AtomicBoolean(false)
        private val saveClaimed = AtomicBoolean(false)
        val cancelled get() = cancelledFlag.get()
        internal fun cancel() { cancelledFlag.set(true) }
        fun claimSave(): Boolean {
            if (cancelled || !saveClaimed.compareAndSet(false,true)) return false
            return !cancelled
        }
        @Volatile var taskId: Long = 0
    }
    private val active = AtomicReference<Ticket?>()
    fun begin(target: String): Ticket = Ticket(target).also { active.getAndSet(it)?.cancel() }
    fun current(ticket: Ticket): Boolean = active.get() === ticket && !ticket.cancelled
    fun cancel(ticket: Ticket) { ticket.cancel(); active.compareAndSet(ticket,null) }
    fun invalidate() { active.getAndSet(null)?.cancel() }
    fun ticket(): Ticket? = active.get()
    fun finish(ticket: Ticket): Boolean = !ticket.cancelled && active.compareAndSet(ticket, null)
}
