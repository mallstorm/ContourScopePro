package ms.contour.scope.uce

import android.os.SystemClock

/** Fresh, in-memory observations only while the user has explicitly opened the quick button.
 * No shared UID, old persisted evidence, IP guesses, analytics or keyword-only candidates are used. */
internal object AppAdQuickEvidence {
    const val WINDOW_MS = 30_000L
    const val SESSION_MS = 180_000L
    private const val LIMIT = 80
    private val roots by lazy { AdDomains.knownAdRoots().toHashSet() }
    class Session internal constructor(val scope: AppAdScope, val started: Long) {
        internal val names = LinkedHashMap<String, Long>(16, 0.75f, true)
    }
    @Volatile private var active: Session? = null

    @Synchronized fun arm(scope: AppAdScope, now: Long = SystemClock.elapsedRealtime()): Session {
        active?.names?.clear()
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
        if (!knownAd(host)) return
        synchronized(this) {
            if (!isCurrent(session, now)) return
            session.names[host] = now
            while (session.names.size > LIMIT) session.names.remove(session.names.keys.first())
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

    @Synchronized fun close(session: Session) {
        session.names.clear()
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
