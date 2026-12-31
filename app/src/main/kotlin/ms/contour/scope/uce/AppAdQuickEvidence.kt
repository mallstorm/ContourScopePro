package ms.contour.scope.uce

import android.os.SystemClock

/** Fresh, in-memory observations only while the user explicitly arms the chosen package.
 * Unknown names are diagnostic only; they never become automatic block rules. */
internal object AppAdQuickEvidence {
    const val WINDOW_MS = 30_000L
    const val SESSION_MS = 180_000L
    const val SAMPLE_MS = 10_000L
    private const val MIN_SAMPLE_MS = 3_000L
    private const val LIMIT = 80
    private const val NAME_LIMIT = 160
    private const val IP_LIMIT = 80
    private const val MARK_LIMIT = 3
    private val roots by lazy { AdDomains.knownAdRoots().toHashSet() }

    enum class Playback { AD, VIDEO }
    internal data class Sample(val from: Long, val at: Long, val names: Set<String>, val ips: Set<String>)
    data class Candidate(val host: String, val adSamples: Int)
    data class Comparison(val ads: Int, val videos: Int, val adNames: Int, val videoNames: Int,
        val shared: Int, val adIps: Int, val videoIps: Int, val candidates: List<Candidate>) {
        val comparable: Boolean get() = ads > 0 && videos > 0 && adNames > 0 && videoNames > 0
        fun summary(): String = when {
            ads == 0 || videos == 0 -> "Отметьте рекламу и обычное видео."
            !comparable -> "Нет новых имён в одном из замеров. Возможны загруженные ранее данные или общий канал."
            candidates.isEmpty() -> "Отдельных неизвестных имён в замерах не видно."
            else -> "Только в замерах рекламы — показано до 5 имён. Это не доказанные рекламные серверы."
        }
    }
    data class Mark(val accepted: Boolean, val names: Int = 0, val ips: Int = 0,
        val comparison: Comparison)

    class Session internal constructor(val scope: AppAdScope, val started: Long) {
        internal val names = LinkedHashMap<String, Long>(16, 0.75f, true) // known advertising only
        internal val observed = LinkedHashMap<String, Long>(16, 0.75f, true)
        internal val addresses = LinkedHashMap<String, Long>(16, 0.75f, true)
        internal val ads = ArrayDeque<Sample>()
        internal val videos = ArrayDeque<Sample>()
        internal var lastMark = started
        internal fun clear() { names.clear(); observed.clear(); addresses.clear(); ads.clear(); videos.clear() }
    }
    @Volatile private var active: Session? = null

    @Synchronized fun arm(scope: AppAdScope, now: Long = SystemClock.elapsedRealtime()): Session {
        active?.clear()
        return Session(scope, now).also { active = it }
    }

    fun isCurrent(session: Session, now: Long = SystemClock.elapsedRealtime()): Boolean =
        active === session && now >= session.started && now - session.started < SESSION_MS

    fun observe(scope: AppAdScope, host: String) {
        if (active?.scope == scope) observe(scope, host, SystemClock.elapsedRealtime())
    }

    fun observe(scope: AppAdScope, host: String, now: Long) {
        val session = active ?: return
        if (session.scope != scope || !isCurrent(session, now)) return
        val named = AdDomains.normalize(host) == host
        val ip = !named && AppDomains.normalizeEndpoint(host) == host
        if (!named && !ip) return
        val known = named && knownAd(host)
        synchronized(this) {
            if (!isCurrent(session, now)) return
            fun put(map: LinkedHashMap<String, Long>, limit: Int) {
                map[host] = now
                while (map.size > limit) map.remove(map.keys.first())
            }
            if (named) put(session.observed, NAME_LIMIT) else put(session.addresses, IP_LIMIT)
            if (known) put(session.names, LIMIT)
        }
    }

    private fun knownAd(host: String): Boolean =
        AdDomains.normalize(host) == host && !AdDomains.essential(host) && AdDomains.inside(host, roots)

    @Synchronized fun candidates(session: Session, rules: List<String>, remaining: Int, now: Long = SystemClock.elapsedRealtime()): List<String> {
        if (!isCurrent(session, now) || remaining <= 0) return emptyList()
        val blocked = rules.toHashSet()
        return session.names.entries.filter { (host, at) ->
            at >= session.started && at <= now && now - at <= WINDOW_MS && !AdDomains.inside(host, blocked)
        }.sortedByDescending { it.value }.map { it.key }.take(remaining)
    }

    /** Two independently labelled, non-overlapping windows. Clicking does not read the player or its encrypted payload. */
    @Synchronized fun mark(session: Session, phase: Playback, now: Long = SystemClock.elapsedRealtime()): Mark {
        if (!isCurrent(session, now)) return Mark(false, comparison = emptyComparison())
        val from = maxOf(session.started, session.lastMark, now - SAMPLE_MS)
        if (now - from < MIN_SAMPLE_MS) return Mark(false, comparison = comparisonLocked(session))
        fun between(map: Map<String, Long>) = map.entries.filter { it.value > from && it.value <= now }.map { it.key }.toSet()
        val sample = Sample(from, now, between(session.observed), between(session.addresses))
        val target = if (phase == Playback.AD) session.ads else session.videos
        target.addLast(sample)
        while (target.size > MARK_LIMIT) target.removeFirst()
        session.lastMark = now
        return Mark(true, sample.names.size, sample.ips.size, comparisonLocked(session))
    }

    @Synchronized fun comparison(session: Session, now: Long = SystemClock.elapsedRealtime()): Comparison =
        if (isCurrent(session, now)) comparisonLocked(session) else emptyComparison()

    private fun emptyComparison() = Comparison(0, 0, 0, 0, 0, 0, 0, emptyList())

    private fun comparisonLocked(session: Session): Comparison {
        val ads = session.ads.flatMap { it.names }.toSet()
        val videos = session.videos.flatMap { it.names }.toSet()
        // Even a single appearance in ordinary playback excludes a host. No terms/IP/tracker/shared-service guesses.
        val suspected = if (ads.isEmpty() || videos.isEmpty()) emptyList() else (ads - videos).asSequence()
            .filter { !knownAd(it) && !AdDomains.essential(it) && AdDomains.classify(it) != AdDomains.Kind.TRACK }
            .map { host -> Candidate(host, session.ads.count { host in it.names }) }
            .sortedWith(compareByDescending<Candidate> { it.adSamples }.thenBy { it.host }).take(5).toList()
        return Comparison(session.ads.size, session.videos.size, ads.size, videos.size, ads.intersect(videos).size,
            session.ads.flatMap { it.ips }.toSet().size, session.videos.flatMap { it.ips }.toSet().size, suspected)
    }

    @Synchronized fun close(session: Session) {
        session.clear()
        if (active === session) active = null
    }

    /** Never broaden a host to its root, share lists, or target an old card after reset/re-add. */
    fun add(routes: List<AppRoute>, cardId: String, scope: AppAdScope, hosts: List<String>): List<AppRoute>? {
        val card = routes.singleOrNull { it.id == cardId && it.adScope(scope.pkg) == scope && it.enabled && it.assigned } ?: return null
        val previous = card.effectiveAds(scope.pkg).toHashSet()
        val additions = hosts.distinct().filter { knownAd(it) && !AdDomains.inside(it, previous) }
            .take((AppRoutes.MAX_SITES - card.manualAds(scope.pkg).size).coerceAtLeast(0))
        if (additions.isEmpty()) return null
        return routes.map { if (it.id == card.id) card.withManualAds(scope.pkg, card.manualAds(scope.pkg) + additions) else it }
    }
}
