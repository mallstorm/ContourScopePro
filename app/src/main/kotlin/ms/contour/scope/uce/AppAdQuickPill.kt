package ms.contour.scope.uce

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.ScrollView
import android.text.TextUtils

/** Single native Android strip; details only on explicit tap, no full-screen overlay or app-content UI. */
internal class AppAdQuickPill(private val context: Context, private val appName: String) {
    private val density = context.resources.displayMetrics.density
    private fun dp(n: Int) = (n * density + 0.5f).toInt()
    private fun round(color: Int, corners: Int) = GradientDrawable().apply {
        setColor(color); cornerRadius = dp(corners).toFloat()
    }
    val root = LinearLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(dp(3), dp(2), dp(3), dp(2))
        background = GradientDrawable().apply {
            setColor(Color.rgb(21, 39, 48)); cornerRadius = dp(23).toFloat()
            setStroke(dp(1), Color.rgb(70, 127, 145))
        }
        elevation = dp(4).toFloat()
    }
    private val row = LinearLayout(context).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
    }
    private fun button(label: String, hint: String, width: Int, accent: Boolean = false): Button =
        Button(context).apply {
            text = label; contentDescription = hint
            isAllCaps = false; textSize = 13f; typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setSingleLine(true); ellipsize = TextUtils.TruncateAt.END
            setTextColor(if (accent) Color.rgb(12, 25, 31) else Color.rgb(223, 234, 236))
            setPadding(0, 0, 0, 0); minWidth = 0; minHeight = 0; minimumWidth = 0; minimumHeight = 0
            stateListAnimator = null
            background = RippleDrawable(ColorStateList.valueOf(if (accent) 0x33102129 else 0x44ffffff),
                round(if (accent) Color.rgb(111, 202, 221) else Color.TRANSPARENT, 19),
                round(Color.WHITE, 19))
            row.addView(this, LinearLayout.LayoutParams(dp(width), dp(44)))
        }

    val handle = button(appName.take(12), "Контур: переместить плашку для " + appName, 60).apply { textSize = 11f }
    val ad = button("Реклама", "Отметить рекламу и заблокировать свежие известные домены " + appName, 80, true)
    val video = button("Видео", "Отметить обычное видео " + appName, 60)
    val info = button("ⓘ", "Сравнение наблюдений " + appName, 34)
    val dismiss = button("×", "Закрыть плашку Контур", 34)
    private val report = TextView(context).apply {
        setPadding(dp(9), dp(5), dp(9), dp(9))
        setTextColor(Color.rgb(223, 234, 236)); textSize = 11f
    }
    private val reportArea = ScrollView(context).apply {
        isFillViewport = false
        visibility = View.GONE
        addView(report)
    }
    init {
        root.addView(row)
        root.addView(reportArea, LinearLayout.LayoutParams(dp(268), dp(164)))
    }

    val expanded: Boolean get() = reportArea.visibility == View.VISIBLE
    fun toggle(comparison: AppAdQuickEvidence.Comparison) {
        reportArea.visibility = if (expanded) View.GONE else View.VISIBLE
        showReport(comparison)
    }
    fun busy(value: Boolean) {
        ad.isEnabled = !value; video.isEnabled = !value
        ad.text = if (value) "…" else "Реклама"
        ad.alpha = if (value) 0.65f else 1f
    }

    fun showReport(c: AppAdQuickEvidence.Comparison) {
        info.setTextColor(if (c.ads > 0 && c.videos > 0) Color.rgb(111, 202, 221) else Color.rgb(223, 234, 236))
        if (!expanded) return
        report.text = buildString {
            append("Контур · ").append(appName.take(40)).append("\n")
            append("Реклама: ").append(c.ads).append(" зам. / ").append(c.adNames).append(" имён")
            append("\nВидео: ").append(c.videos).append(" зам. / ").append(c.videoNames).append(" имён")
            append("\nОбщих имён: ").append(c.shared)
            append("\nIP без имени: ").append(c.adIps).append(" / ").append(c.videoIps)
            append("\n").append(c.summary())
            for (candidate in c.candidates) append("\n• ").append(candidate.host.take(72)).append(" (").append(candidate.adSamples).append(" зам.)")
            if (c.candidates.isNotEmpty()) append("\nНе блокируются автоматически.")
        }
    }
}
