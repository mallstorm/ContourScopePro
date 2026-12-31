package ms.contour.scope.uce

import kotlinx.coroutines.CompletableDeferred
import java.util.IdentityHashMap
import java.util.concurrent.Executors

/** One application-owned writer, not tied to the lifetime of a Compose sheet. */
internal object AppRouteSaveQueue {
    class Ticket(val routes: List<AppRoute>) {
        val result = CompletableDeferred<Result<List<AppRoute>>>()
    }
    private val worker = Executors.newSingleThreadExecutor { task -> Thread(task, "ContourRouteSettings").apply { isDaemon = true } }
    private val latest = IdentityHashMap<UceDatabase, Ticket>()

    @Synchronized fun pending(db: UceDatabase): Ticket? = latest[db]

    @Synchronized fun submit(db: UceDatabase, routes: List<AppRoute>): Ticket {
        val ticket = Ticket(routes)
        latest[db] = ticket
        worker.execute {
            val result = runCatching { AppRoutes.save(db, ticket.routes); AppRoutes.normalize(ticket.routes) }
            synchronized(this) {
                if (latest[db] === ticket) latest.remove(db)
            }
            ticket.result.complete(result)
        }
        return ticket
    }
}
