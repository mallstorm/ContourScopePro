package ms.contour.scope.uce

/** Выбор сервера карточки: основной, затем её запасные, затем общий резерв UCE. */
object AppReserve {
    const val BACKUPS = 9
    /** Сколько отказавший сервер не предлагается повторно. */
    const val RETRY_MS = 10 * 60_000L
    private const val FROM_POOL = 5

    /**
     * Замены по порядку. Из общего резерва берутся только рабочие серверы той же страны, что и основной,
     * пока пользователь сам не разрешил любую: карточка «через US» не должна молча уйти в другую страну.
     */
    fun candidates(route: AppRoute, primary: ServerRecord?, pool: List<ServerRecord>, failed: Set<Long>,
                   servicePreference: (Long) -> Int = { 0 }): List<Long> {
        val own = route.chain().filter { it !in failed }
        if (!route.autoReserve) return own
        val country = primary?.country.orEmpty()
        if (!route.anyCountry && country.isEmpty()) return own
        val known = route.chain().toSet()
        val extra = pool.asSequence()
            .filter { it.id !in known && it.id !in failed && !it.blocked && it.status.working && AppRoutes.usable(it) }
            .filter { !route.decrypt || AppRoutes.worksWithDecrypt(it.protocol) }
            .filter { route.anyCountry || it.country.equals(country, true) }
            .sortedWith(compareByDescending<ServerRecord> { it.reserve }.thenByDescending { it.favorite }.thenByDescending { servicePreference(it.id) }.thenByDescending { it.score }
                .thenBy { if (it.latencyMs < 0) Long.MAX_VALUE else it.latencyMs }.thenBy { it.id })
            .take(FROM_POOL).map { it.id }.toList()
        return own + extra
    }

    /** Очередь для смены по расписанию: отмеченные серверы по кругу после работающего, без отказавших. */
    fun rotation(chain: List<Long>, active: Long, failed: Set<Long>): List<Long> {
        val at = chain.indexOf(active)
        val order = if (at < 0) chain else chain.drop(at + 1) + chain.take(at)
        return order.filter { it > 0 && it != active && it !in failed }
    }
}

/** Отказ засчитывается только после нескольких неудач подряд: одна потерянная проверка сервер не меняет. */
class FailureWatch(private val threshold: Int = 2) {
    private val misses = HashMap<Long, Int>()
    private val seen = HashSet<Long>()
    /** Сервер, не ответивший на самой первой проверке, считается отказавшим сразу, без второй попытки. */
    @Synchronized fun report(id: Long, ok: Boolean): Boolean {
        val firstRound = seen.add(id)
        if (ok) { misses.remove(id); return false }
        val count = (misses[id] ?: 0) + 1
        misses[id] = count
        return count >= threshold || firstRound
    }
    @Synchronized fun suspicious(): Boolean = misses.isNotEmpty()
    @Synchronized fun forget(id: Long) { misses.remove(id) }
    @Synchronized fun clear() { misses.clear(); seen.clear() }
}
