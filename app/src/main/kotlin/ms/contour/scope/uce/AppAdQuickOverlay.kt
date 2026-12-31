package ms.contour.scope.uce

import android.content.Context
import android.content.Intent
import android.graphics.PixelFormat
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.view.Gravity
import android.view.WindowManager
import android.widget.LinearLayout
import android.widget.Toast
import java.util.concurrent.Executor
import java.util.concurrent.atomic.AtomicLong
import kotlinx.coroutines.runBlocking

/** One optional, small, explicitly armed overlay owned by the current VPN.
 * It observes network names only: no screenshots, accessibility, input automation, or app UI inspection.
 */
internal class AppAdQuickOverlay(private val context: Context, private val worker: Executor,
    private val owns: (AppAdScope) -> Boolean, private val apply: () -> Unit) {
    companion object {
        const val ACTION = "ms.contour.scope.approutes.QUICK_AD"
    }
    private val handler = Handler(Looper.getMainLooper())
    private val token = AtomicLong()
    private val manager = context.getSystemService(Context.WINDOW_SERVICE) as WindowManager
    private var view: LinearLayout? = null
    private var evidence: AppAdQuickEvidence.Session? = null
    private data class Outcome(val text: String, val appliedRoutes: List<AppRoute>? = null, val retry: Boolean = false, val applied: String = "")

    private fun ready(scope: AppAdScope, applied: String): Boolean {
        val state = AppRouteService.state.value
        return Settings.canDrawOverlays(context) && owns(scope) && state.phase == AppRoutesPhase.ON &&
            state.tapped && !state.applying && applied.isNotEmpty() && state.applied == applied
    }

    private fun unique(scope: AppAdScope): Boolean = runCatching {
        val pm = context.packageManager
        val uid = pm.getPackageUid(scope.pkg, 0)
        AppAdUidPolicy.uniquePackage(listOf(scope.pkg), pm.getPackagesForUid(uid)?.toList()) == scope.pkg
    }.getOrDefault(false)

    fun open(intent: Intent) {
        close()
        val t = token.get()
        val pkg = intent.getStringExtra("package").orEmpty()
        val epoch = intent.getStringExtra("epoch").orEmpty()
        val cardId = intent.getStringExtra("card").orEmpty()
        if (pkg.isBlank() || cardId.isBlank() || !AppAdScope.validEpoch(epoch)) return
        val scope = AppAdScope(pkg, epoch)
        val applied = AppRouteService.state.value.applied
        if (!ready(scope, applied)) { toast("Сначала примените маршруты и разрешите показ поверх приложений"); return }
        val session = AppAdQuickEvidence.arm(scope)
        evidence = session
        runCatching { worker.execute {
            val configuration = runCatching {
                val db = UceEngine.get(context).db
                val routes = AppRoutes.load(db)
                val card = routes.single { it.id == cardId && it.adScope(pkg) == scope && it.enabled && it.assigned }
                check(unique(scope) && AppRouteSaveQueue.pending(db) == null && AppRoutes.encode(routes) == applied && ready(scope, applied))
                Triple(db, routes, card)
            }.getOrNull()
            handler.post {
                if (token.get() != t) return@post
                if (configuration != null && AppAdQuickEvidence.isCurrent(session) && ready(scope, applied)) {
                    val (db, routes, card) = configuration
                    show(t, card, session, routes, applied, db)
                } else { close(); toast("Карточка изменена или ещё не применена") }
            }
        } }.onFailure { close(); toast("Маршрутизация остановлена") }
    }

    private fun show(t: Long, card: AppRoute, session: AppAdQuickEvidence.Session, expected: List<AppRoute>,
        applied: String, db: UceDatabase) {
        val pkg = session.scope.pkg
        val name = card.apps.first { it.pkg == pkg }.label.take(40)
        val density = context.resources.displayMetrics.density
        fun dp(n: Int) = (n * density + 0.5f).toInt()
        val pill = AppAdQuickPill(context, name)
        val panel = pill.root
        val params = WindowManager.LayoutParams(WindowManager.LayoutParams.WRAP_CONTENT, WindowManager.LayoutParams.WRAP_CONTENT,
            WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL,
            PixelFormat.TRANSLUCENT).apply { gravity = Gravity.END or Gravity.BOTTOM; x = dp(6); y = dp(60) }
        if (!runCatching { manager.addView(panel, params) }.isSuccess) { close(); toast("Не удалось открыть плашку поверх приложения"); return }
        view = panel
        // Dock at a selected screen edge instead of covering the centre of the player.
        var top = false
        fun dock(atTop: Boolean) {
            top = atTop
            params.gravity = Gravity.END or (if (top) Gravity.TOP else Gravity.BOTTOM)
            params.y = dp(if (top) 12 else 60)
            runCatching { manager.updateViewLayout(panel, params) }
        }
        pill.handle.setOnClickListener { dock(!top) }
        var downY = 0f
        pill.handle.setOnTouchListener { _, event ->
            when (event.actionMasked) {
                android.view.MotionEvent.ACTION_DOWN -> { downY = event.rawY; true }
                android.view.MotionEvent.ACTION_MOVE -> true
                android.view.MotionEvent.ACTION_UP -> {
                    if (kotlin.math.abs(event.rawY - downY) < dp(20)) pill.handle.performClick()
                    else dock(event.rawY < context.resources.displayMetrics.heightPixels / 2f)
                    true
                }
                android.view.MotionEvent.ACTION_CANCEL -> true
                else -> false
            }
        }
        pill.dismiss.setOnClickListener { close() }

        var busy = false
        var currentApplied = applied
        var currentRoutes = expected
        var currentCard = card
        pill.info.setOnClickListener {
            if (!busy && token.get() == t && ready(session.scope, currentApplied) && AppAdQuickEvidence.isCurrent(session))
                pill.toggle(AppAdQuickEvidence.comparison(session))
        }
        val check = object : Runnable {
            override fun run() {
                if (token.get() != t) return
                if (!AppAdQuickEvidence.isCurrent(session) || (!busy && !ready(session.scope, currentApplied))) { close(); return }
                handler.postDelayed(this, 750L)
            }
        }
        handler.postDelayed(check, 750L)
        pill.video.setOnClickListener {
            if (busy || token.get() != t) return@setOnClickListener
            if (!ready(session.scope, currentApplied) || !AppAdQuickEvidence.isCurrent(session)) { close(); return@setOnClickListener }
            val marked = AppAdQuickEvidence.mark(session, AppAdQuickEvidence.Playback.VIDEO)
            pill.showReport(marked.comparison)
            toast(if (marked.accepted) "Видео: " + marked.names + " новых имён, IP: " + marked.ips + ". ⓘ — сравнение"
                else "Подождите хотя бы 3 секунды между отметками")
        }
        pill.ad.setOnClickListener {
            if (busy || token.get() != t) return@setOnClickListener
            if (!ready(session.scope, currentApplied) || !AppAdQuickEvidence.isCurrent(session)) { close(); return@setOnClickListener }
            val tapAt = android.os.SystemClock.elapsedRealtime()
            val marked = AppAdQuickEvidence.mark(session, AppAdQuickEvidence.Playback.AD, tapAt)
            pill.showReport(marked.comparison)
            busy = true; pill.busy(true)
            val prior = currentRoutes
            val priorApplied = currentApplied
            val selectedCard = currentCard
            val remaining = AppRoutes.MAX_SITES - selectedCard.manualAds(pkg).size
            val candidates = AppAdQuickEvidence.candidates(session, selectedCard.effectiveAds(pkg), remaining, tapAt)
            runCatching { worker.execute {
                val active = { token.get() == t && AppAdQuickEvidence.isCurrent(session) && ready(session.scope, priorApplied) && unique(session.scope) }
                val result = runCatching block@{
                    if (!active()) throw AppRouteSaveQueue.Conflict()
                    if (remaining <= 0) return@block Outcome("Лимит ручных правил достигнут")
                    val next = AppAdQuickEvidence.add(prior, selectedCard.id, session.scope, candidates)
                    if (next == null) return@block Outcome(if (marked.accepted) "Нет новых известных доменов за 30 с. ⓘ — сравнение" else "Нет новых известных доменов; между отметками нужно 3 с", retry = true)
                    val ticket = AppRouteSaveQueue.submitQuick(db, prior, next, active) ?: throw AppRouteSaveQueue.Conflict()
                    val saved = runBlocking { ticket.result.await().getOrThrow() }
                    // A close/revoke after the authorized durable write must never start or change another VPN.
                    if (!active() || AppRoutes.load(db) != saved) return@block Outcome("Правила сохранены. Примените их в Контуре")
                    apply()
                    val state = AppRouteService.state.value
                    if (state.phase == AppRoutesPhase.ON && state.applied == AppRoutes.encode(saved) && owns(session.scope))
                        Outcome("Добавлено правил: " + candidates.size + ". Текущая реклама может остаться", saved, retry = true, applied = state.applied)
                    else Outcome("Правила сохранены, но не подтверждено применение")
                }
                handler.post {
                    if (token.get() != t) return@post
                    val outcome = result.getOrElse { Outcome("Настройки изменены или недоступны. Откройте кнопку снова") }
                    if (outcome.retry) {
                        outcome.appliedRoutes?.let { saved ->
                            currentRoutes = saved
                            currentCard = saved.single { it.id == card.id && it.adScope(pkg) == session.scope }
                            currentApplied = outcome.applied
                        }
                        busy = false; pill.busy(false); pill.showReport(AppAdQuickEvidence.comparison(session)); toast(outcome.text)
                    } else { toast(outcome.text); close() }
                }
            } }.onFailure { close(); toast("Маршрутизация остановлена") }
        }
    }

    fun close() {
        token.incrementAndGet()
        // The VPN invokes close from its main thread; worker callbacks use the handler.
        val remove = {
            evidence?.let(AppAdQuickEvidence::close)
            evidence = null
            view?.let { runCatching { manager.removeViewImmediate(it) } }
            view = null
        }
        if (Looper.myLooper() == Looper.getMainLooper()) remove() else handler.post { remove() }
    }

    private fun toast(text: String) { Toast.makeText(context, text, Toast.LENGTH_LONG).show() }
}
