package ms.contour.scope.uce

import kotlinx.coroutines.runBlocking
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/**
 * Проверка серверов карточек до запуска туннеля и подсказки, когда замены нет.
 * Классический прокси проверяется напрямую, как сканером; профили Xray проверит сам туннель.
 */
internal object AppPreflight {
    /** Недавно проверенный сервер заново не проверяется. */
    const val FRESH_MS = 5 * 60_000L
    private const val PARALLEL = 4
    internal const val STARTUP_BUDGET_MS = 1800L

    /** Нужна ли проверка: сервер обычный, не в чёрном списке и давно не проверялся. */
    fun stale(server: ServerRecord?, now: Long): Boolean =
        server != null && server.engine == Engine.NATIVE && !server.blocked && AppRoutes.supported(server.protocol) && now - server.checkedAt > FRESH_MS

    /**
     * Серверы, выбранные в карточках, проверяются до запуска. Не ответившие заменяются по обычным правилам резерва
     * (свои запасные, затем общий резерв). Меняет [current] и [failed]; возвращает записи для журнала.
     */
    fun heal(engine: UceEngine, cards: List<AppRoute>, current: MutableMap<String, Long>, failed: MutableMap<Long, Long>,
             now: Long = System.currentTimeMillis(), usable: (Long) -> Boolean): List<String> {
        val ids = cards.filter { it.enabled }.mapNotNull { current[it.id] }.filter { it > 0 }.distinct().filter { stale(engine.server(it), now) }
        if (ids.isEmpty()) return emptyList()
        val probes = StartupChecks(ids.size.coerceIn(1, PARALLEL), STARTUP_BUDGET_MS, usable)
        try {
            val initial = probes.check(ids)
            val dead = initial.filterValues { !it }.keys
            val notes = ArrayList<String>()
            val pending = ids.count { it !in initial }
            if (pending > 0) notes += "Предпроверка: $pending серверов не успели ответить; контроль продолжится в туннеле"
            if (dead.isEmpty()) return notes
            dead.forEach { failed[it] = now + AppReserve.RETRY_MS }
            val reserve = engine.db.candidates(forApps = true)
            val tried = HashMap(initial)
            for (card in cards) {
                val old = current[card.id] ?: continue
                if (old !in dead) continue
                val excluded = failed.filterValues { it > now }.keys
                val next = AppReserve.candidates(card, engine.server(card.serverId), reserve, excluded).firstOrNull { id ->
                    // Unknown/expired is not evidence of failure or a usable replacement.
                    if (tried.containsKey(id)) tried[id] == true
                    else probes.check(listOf(id))[id]?.also { tried[id] = it } == true
                }
                if (next != null) { current[card.id] = next; notes += "${card.title}: сервер $old не ответил до запуска → $next" }
                else notes += "${card.title}: быстрая предпроверка не подтвердила замену; контроль продолжится в туннеле"
            }
            return notes
        } finally { probes.close() }
    }

    /**
     * One shared monotonic deadline for all selected servers and their reserves.
     * A slow DNS/TCP/TLS probe may finish later on the transport worker, but it cannot
     * block Apply or deliver a late route-selection decision. Unfinished probes are unknown.
     */
    internal class StartupChecks(parallel: Int, budgetMs: Long, private val usable: (Long) -> Boolean) {
        private val deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(budgetMs)
        private val pool = Executors.newFixedThreadPool(parallel) { task ->
            Thread(task, "ContourCardPreflight").apply { isDaemon = true }
        }
        fun check(ids: List<Long>): Map<Long, Boolean> {
            val remaining = deadline - System.nanoTime()
            if (remaining <= 0 || ids.isEmpty()) return emptyMap()
            return pool.invokeAll(ids.map { id -> Callable { id to usable(id) } }, remaining, TimeUnit.NANOSECONDS)
                .mapNotNull { future -> if (future.isCancelled) null else runCatching { future.get() }.getOrNull() }.toMap()
        }
        fun close() { pool.shutdownNow() }
    }

    /** Для карточек, которым замены нет, — рабочий сервер из любой страны. Подставляется только по кнопке пользователя. */
    fun suggest(engine: UceEngine, cards: List<AppRoute>, active: Map<String, Long>, failed: Set<Long>, usable: (Long) -> Boolean): Map<String, Long> {
        val pool = engine.db.candidates(forApps = true)
        val tried = HashMap<Long, Boolean>()
        val out = HashMap<String, Long>()
        for (card in cards) {
            val now = active[card.id] ?: continue
            val next = AppReserve.candidates(card.copy(autoReserve = true, anyCountry = true), engine.server(card.serverId), pool, failed + now)
                .firstOrNull { id -> tried.getOrPut(id) { usable(id) } }
            if (next != null) out[card.id] = next
        }
        return out
    }
    fun usable(engine: UceEngine, id: Long): Boolean {
        val server = engine.server(id) ?: return false
        if (server.blocked || !AppRoutes.supported(server.protocol) || server.engine == Engine.SINGBOX && !server.userProvided) return false
        val result = runCatching { runBlocking { engine.checkClassic(server) } }.getOrElse { return false } ?: return true
        engine.db.record(server.id, result); engine.changed()
        // Прокси, ответивший только на обычный HTTP, приложению не замена.
        return result.outcome == Outcome.SUCCESS && result.https != false
    }

}
