package ms.contour.scope.uce

import java.util.concurrent.Callable
import java.util.concurrent.Executors

/**
 * Проверка серверов карточек до запуска туннеля и подсказки, когда замены нет.
 * Классический прокси проверяется напрямую, как сканером; профили Xray проверит сам туннель.
 */
internal object AppPreflight {
    /** Недавно проверенный сервер заново не проверяется. */
    const val FRESH_MS = 5 * 60_000L
    private const val PARALLEL = 4

    /** Нужна ли проверка: сервер обычный, не в чёрном списке и давно не проверялся. */
    fun stale(server: ServerRecord?, now: Long): Boolean =
        server != null && server.engine == Engine.NATIVE && !server.blocked && AppRoutes.supported(server.protocol) && now - server.checkedAt > FRESH_MS

    /**
     * Серверы, выбранные в карточках, проверяются до запуска. Не ответившие заменяются по обычным правилам резерва
     * (свои запасные, затем общий резерв). Меняет [current] и [failed]; возвращает записи для журнала.
     */
    fun heal(engine: UceEngine, cards: List<AppRoute>, current: MutableMap<String, Long>, failed: MutableMap<Long, Long>,
             usable: (Long) -> Boolean, now: Long = System.currentTimeMillis()): List<String> {
        val ids = cards.filter { it.enabled }.mapNotNull { current[it.id] }.filter { it > 0 }.distinct().filter { stale(engine.server(it), now) }
        if (ids.isEmpty()) return emptyList()
        val pool = Executors.newFixedThreadPool(minOf(PARALLEL, ids.size))
        val dead = try {
            pool.invokeAll(ids.map { id -> Callable { id to usable(id) } }).map { it.get() }.filter { !it.second }.map { it.first }.toSet()
        } finally { pool.shutdownNow() }
        if (dead.isEmpty()) return emptyList()
        dead.forEach { failed[it] = now + AppReserve.RETRY_MS }
        val reserve = engine.db.candidates(forApps = true)
        val tried = HashMap<Long, Boolean>()
        val notes = ArrayList<String>()
        for (card in cards) {
            val old = current[card.id] ?: continue
            if (old !in dead) continue
            val excluded = failed.filterValues { it > now }.keys
            val next = AppReserve.candidates(card, engine.server(card.serverId), reserve, excluded).firstOrNull { id -> tried.getOrPut(id) { usable(id) } }
            if (next != null) { current[card.id] = next; notes += "${card.title}: сервер $old не ответил до запуска → $next" }
            else notes += "${card.title}: сервер $old не ответил до запуска, замены нет"
        }
        return notes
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
}
