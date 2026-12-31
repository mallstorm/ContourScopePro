package ms.contour.scope.uce

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.IdentityHashMap
import java.util.concurrent.Executors

/** One application-owned writer, not tied to the lifetime of a Compose sheet. */
internal object AppRouteSaveQueue {
    class Ticket(val routes: List<AppRoute>) {
        val result = CompletableDeferred<Result<List<AppRoute>>>()
    }
    class Conflict : IllegalStateException("Маршруты уже изменены")
    private val worker = Executors.newSingleThreadExecutor { task -> Thread(task, "ContourRouteSettings").apply { isDaemon = true } }
    private val latest = IdentityHashMap<UceDatabase, Ticket>()
    private val _externalRevision = MutableStateFlow(0L)
    val externalRevision = _externalRevision.asStateFlow()

    @Synchronized fun pending(db: UceDatabase): Ticket? = latest[db]

    @Synchronized fun submit(db: UceDatabase, routes: List<AppRoute>, expected: List<AppRoute>? = null): Ticket =
        queue(db, routes, expected, false) { true }

    /** Refuse an outstanding UI write. Recheck the exact persisted route + live lease on the writer thread. */
    @Synchronized fun submitQuick(db: UceDatabase, expected: List<AppRoute>, routes: List<AppRoute>, current: () -> Boolean): Ticket? =
        if (latest[db] != null) null else queue(db, routes, expected, true, current)

    private fun queue(db: UceDatabase, routes: List<AppRoute>, expected: List<AppRoute>?, external: Boolean, current: () -> Boolean): Ticket {
        val ticket = Ticket(routes)
        latest[db] = ticket
        worker.execute {
            val result = runCatching {
                if (!current() || expected != null && AppRoutes.load(db) != AppRoutes.normalize(expected)) throw Conflict()
                val normalized = AppRoutes.normalize(routes)
                if (!current()) throw Conflict()
                AppRoutes.save(db, normalized)
                normalized
            }
            synchronized(this) {
                if (latest[db] === ticket) latest.remove(db)
                if (external && result.isSuccess) _externalRevision.value++
            }
            ticket.result.complete(result)
        }
        return ticket
    }
}
