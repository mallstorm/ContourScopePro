package ms.contour.scope.uce

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.PixelFormat
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.view.Gravity
import android.view.WindowManager
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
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
        fun intent(context: Context, card: String, scope: AppAdScope) =
            Intent(context, AppRouteService::class.java).setAction(ACTION)
                .putExtra("card", card).putExtra("package", scope.pkg).putExtra("epoch", scope.epoch)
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
        fun dp(n: Int) = (n * density).toInt()
        val panel = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(8), dp(5), dp(8), dp(5))
            background = GradientDrawable().apply { setColor(Color.rgb(16, 45, 58)); cornerRadius = dp(12).toFloat(); setStroke(dp(1), Color.rgb(78, 180, 222)) }
        }
        val title = TextView(context).apply { text = "Контур · " + name; setTextColor(Color.WHITE); textSize = 12f; maxLines = 1 }
        val detail = TextView(context).apply { text = "Нажмите при показе рекламы"; setTextColor(Color.WHITE); textSize = 11f; maxLines = 3 }
        val action = Button(context).apply { text = "Реклама сейчас"; isAllCaps = false; contentDescription = "Заблокировать свежие известные рекламные домены " + name }
        val dismiss = Button(context).apply { text = "×"; textSize = 18f; minWidth = 0; minimumWidth = 0; contentDescription = "Закрыть окно Контур"; setPadding(0,0,0,0) }
        val header = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL
            addView(title, LinearLayout.LayoutParams(0, dp(40), 1f))
            addView(dismiss, LinearLayout.LayoutParams(dp(44), dp(44)))
        }
        title.gravity = Gravity.CENTER_VERTICAL
        panel.addView(header); panel.addView(detail); panel.addView(action)
        val params = WindowManager.LayoutParams(dp(188), WindowManager.LayoutParams.WRAP_CONTENT,
            WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL,
            PixelFormat.TRANSLUCENT).apply { gravity = Gravity.END or Gravity.TOP; x = dp(8); y = dp(92) }
        if (!runCatching { manager.addView(panel, params) }.isSuccess) { close(); toast("Не удалось открыть кнопку поверх приложения"); return }
        view = panel
        // Move only our own window using its label; never consume touches outside the panel.
        var downX = 0f; var downY = 0f; var initialX = 0; var initialY = 0
        title.setOnTouchListener { _, event ->
            when (event.actionMasked) {
                android.view.MotionEvent.ACTION_DOWN -> { downX = event.rawX; downY = event.rawY; initialX = params.x; initialY = params.y; true }
                android.view.MotionEvent.ACTION_MOVE -> {
                    val metrics = context.resources.displayMetrics
                    params.x = (initialX - (event.rawX - downX).toInt()).coerceIn(0, (metrics.widthPixels - panel.width).coerceAtLeast(0))
                    params.y = (initialY + (event.rawY - downY).toInt()).coerceIn(0, (metrics.heightPixels - panel.height - dp(32)).coerceAtLeast(0))
                    runCatching { manager.updateViewLayout(panel, params) }
                    true
                }
                android.view.MotionEvent.ACTION_UP -> { title.performClick(); true }
                else -> false
            }
        }
        dismiss.setOnClickListener { close() }
        var busy = false
        var currentApplied = applied
        var currentRoutes = expected
        var currentCard = card
        val check = object : Runnable {
            override fun run() {
                if (token.get() != t) return
                if (!AppAdQuickEvidence.isCurrent(session) || (!busy && !ready(session.scope, currentApplied))) { close(); return }
                handler.postDelayed(this, 750L)
            }
        }
        handler.postDelayed(check, 750L)
        action.setOnClickListener {
            if (busy || token.get() != t) return@setOnClickListener
            if (!ready(session.scope, currentApplied) || !AppAdQuickEvidence.isCurrent(session)) { close(); return@setOnClickListener }
            busy = true; action.isEnabled = false; detail.text = "Проверяю свежие соединения…"
            val prior = currentRoutes
            val priorApplied = currentApplied
            val selectedCard = currentCard
            runCatching { worker.execute {
                val active = { token.get() == t && AppAdQuickEvidence.isCurrent(session) && ready(session.scope, priorApplied) && unique(session.scope) }
                val result = runCatching block@{
                    if (!active()) throw AppRouteSaveQueue.Conflict()
                    val rules = selectedCard.effectiveAds(pkg)
                    val remaining = AppRoutes.MAX_SITES - selectedCard.manualAds(pkg).size
                    if (remaining <= 0) return@block Outcome("Лимит ручных правил достигнут")
                    val candidates = AppAdQuickEvidence.candidates(session, rules, remaining)
                    val next = AppAdQuickEvidence.add(prior, selectedCard.id, session.scope, candidates)
                    if (next == null) return@block Outcome("Новых известных рекламных узлов нет", retry = true)
                    val ticket = AppRouteSaveQueue.submitQuick(db, prior, next, active) ?: throw AppRouteSaveQueue.Conflict()
                    val saved = runBlocking { ticket.result.await().getOrThrow() }
                    // A close/revoke after the authorized durable write must never start or change another VPN.
                    if (!active() || AppRoutes.load(db) != saved) return@block Outcome("Правила сохранены. Примените их в Контуре")
                    apply()
                    val state = AppRouteService.state.value
                    if (state.phase == AppRoutesPhase.ON && state.applied == AppRoutes.encode(saved) && owns(session.scope))
                        Outcome("Применены правила: " + candidates.size + ". Реклама может остаться", saved, retry = true, applied = state.applied)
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
                        busy = false; action.isEnabled = true; detail.text = outcome.text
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
