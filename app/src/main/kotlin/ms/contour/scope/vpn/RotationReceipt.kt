package ms.contour.scope.vpn

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Deferred

/** One request across the UI/worker and the service, with no persistent stale success. */
internal class RotationReceipt {
    data class Result(val verified: Boolean, val message: String)
    class Ticket internal constructor(val id: Long, val from: String, val to: String) {
        internal val reply = CompletableDeferred<Result>()
        val result: Deferred<Result> get() = reply
    }

    private var sequence = 0L
    private var pending: Ticket? = null

    @Synchronized fun open(from: String, to: String): Ticket? {
        if (from.isBlank() || to.isBlank() || from == to || pending != null) return null
        return Ticket(++sequence, from, to).also { pending = it }
    }

    @Synchronized fun matches(id: Long, from: String, to: String): Boolean =
        pending?.let { it.id == id && it.from == from && it.to == to } == true

    @Synchronized fun finish(id: Long, result: Result, commit: () -> Unit = {}): Boolean {
        val ticket = pending?.takeIf { it.id == id } ?: return false
        commit()
        pending = null
        return ticket.reply.complete(result)
    }

    @Synchronized fun discard(id: Long) {
        pending?.takeIf { it.id == id }?.let { pending = null; it.reply.cancel() }
    }
}

/** Exclude any configured direct split or overridden address from the control hosts. */
internal fun rotationControlTargets(directDomains: Collection<String>, overriddenDomains: Collection<String>): Array<String> {
    val excluded = (directDomains + overriddenDomains).map { raw ->
        raw.trim().lowercase().removePrefix("http://").removePrefix("https://").substringBefore('/')
            .removePrefix("*.").removePrefix("domain:").trimEnd('.')
    }.filter { it.isNotBlank() }
    return arrayOf("www.gstatic.com", "cp.cloudflare.com")
        .filterNot { target -> excluded.any { target == it || target.endsWith(".$it") } }.toTypedArray()
}
