package ms.contour.scope.ui

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.*
import android.os.SystemClock
import android.view.View
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import kotlin.math.min

/** Timeline of the approved 8.1-second silent vector animation. No media or decoding dependency. */
internal object PhaseTimeline {
    const val DURATION_MS = 8100L
    fun progress(elapsedMs: Long): Float = (elapsedMs.coerceAtLeast(0L) / 2370f).coerceAtMost(3.4f)
    fun ease(t: Float, start: Float, finish: Float): Float {
        val x = ((t - start) / (finish - start)).coerceIn(0f, 1f)
        return x * x * (3f - 2f * x)
    }
}

@Composable
internal fun PhaseSplash(modifier: Modifier = Modifier, onFinished: () -> Unit) {
    AndroidView(factory = { PhaseSplashView(it, onFinished) }, modifier = modifier)
}

private class PhaseSplashView(context: Context, private val onFinished: () -> Unit) : View(context) {
    private val brush = Paint(Paint.ANTI_ALIAS_FLAG)
    private val ring = Path().apply {
        arcTo(RectF(29f, 29f, 79f, 79f), -78.2f, -286.8f, true)
    }
    private val needle = Path().apply {
        moveTo(69f, 39f); lineTo(60f, 60f); lineTo(41f, 68f); lineTo(49f, 48f); close()
    }
    private val facet = Path().apply {
        moveTo(69f, 39f); lineTo(60f, 60f); lineTo(41f, 68f); lineTo(54f, 54f); close()
    }
    private val partial = Path()
    private val ringMeasure = PathMeasure(ring, false)
    private val needleMeasure = PathMeasure(needle, false)
    private val mint = Color.rgb(129, 255, 224)
    private val teal = Color.rgb(27, 189, 175)
    private val warm = Color.rgb(216, 203, 180)
    private val muted = Color.rgb(184, 174, 155)
    private val arcGradient = LinearGradient(29f, 28f, 78f, 80f,
        intArrayOf(mint, Color.rgb(56, 227, 196), teal), null, Shader.TileMode.CLAMP)
    private val needleGradient = LinearGradient(41f, 65f, 69f, 39f,
        Color.rgb(70, 222, 205), Color.rgb(213, 255, 241), Shader.TileMode.CLAMP)
    private var backgroundGradient: Shader? = null
    private var halo: Shader? = null
    private var start = 0L
    private var complete = false

    init {
        contentDescription = "Контур Scope Pro. Нажмите, чтобы пропустить заставку."
        isClickable = true
        isFocusable = true
        setOnClickListener { finish() }
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        if (start == 0L) start = SystemClock.uptimeMillis()
        if (!ValueAnimator.areAnimatorsEnabled()) finish() else invalidate()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w <= 0 || h <= 0) return
        backgroundGradient = LinearGradient(0f, 0f, w.toFloat(), h.toFloat(),
            intArrayOf(Color.rgb(5, 19, 35), Color.rgb(10, 34, 48), Color.rgb(18, 16, 35)),
            floatArrayOf(0f, .58f, 1f), Shader.TileMode.CLAMP)
        halo = RadialGradient(w * .50f, h * .39f, min(w * .72f, h * .48f),
            intArrayOf(Color.argb(95, 13, 75, 82), Color.TRANSPARENT), null, Shader.TileMode.CLAMP)
    }

    private fun finish() {
        if (complete) return
        complete = true
        post { onFinished() }
    }

    private fun paint(color: Int, style: Paint.Style = Paint.Style.FILL, width: Float = 1f, alpha: Float = 1f, shader: Shader? = null) {
        brush.shader = shader
        brush.style = style
        brush.strokeWidth = width
        brush.strokeCap = Paint.Cap.ROUND
        brush.strokeJoin = Paint.Join.ROUND
        brush.color = color
        brush.alpha = (Color.alpha(color) * alpha.coerceIn(0f, 1f)).toInt()
    }

    private fun drawSegment(canvas: Canvas, measure: PathMeasure, portion: Float) {
        if (portion <= 0f) return
        partial.reset()
        measure.getSegment(0f, measure.length * portion, partial, true)
        canvas.drawPath(partial, brush)
    }

    private fun title(canvas: Canvas, text: String, cx: Float, cy: Float, px: Float, tracking: Float,
                      color: Int, alpha: Float, bold: Boolean) {
        if (alpha <= 0f) return
        paint(color, alpha = alpha)
        brush.typeface = Typeface.create("sans-serif", if (bold) Typeface.BOLD else Typeface.NORMAL)
        brush.textSize = px
        val total = brush.measureText(text) + tracking * (text.length - 1)
        var x = cx - total / 2
        val y = cy - (brush.ascent() + brush.descent()) / 2
        for (ch in text) {
            val glyph = ch.toString()
            canvas.drawText(glyph, x, y, brush)
            x += brush.measureText(glyph) + tracking
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width == 0 || height == 0) return
        val elapsed = SystemClock.uptimeMillis() - start
        val t = PhaseTimeline.progress(elapsed)
        fun ease(a: Float, b: Float) = PhaseTimeline.ease(t, a, b)
        paint(Color.WHITE, shader = backgroundGradient)
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), brush)
        paint(Color.WHITE, shader = halo)
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), brush)

        val unit = min(width / 1080f, height / 1500f)
        val cx = width * .5f
        val cy = height * .39f
        canvas.save()
        canvas.translate(cx, cy)
        canvas.scale(8.5f * unit, 8.5f * unit)
        canvas.translate(-54f, -54f)

        // Original vector lines gather towards the mark before the closed shape emerges.
        val fanAlpha = ease(.04f, .26f) * (1f - ease(.85f, 1.40f))
        paint(Color.rgb(44, 163, 170), Paint.Style.STROKE, .18f, fanAlpha * .48f)
        for (i in 0..6) {
            val y = 20f + i * 9f
            val fan = Path().apply {
                moveTo(-6f, y + (i - 3) * 3f)
                lineTo(9f + i * 2f, y)
                lineTo(22f + i * 1.3f, 31f + i * 6f)
            }
            canvas.drawPath(fan, brush)
        }
        val assembled = ease(1.08f, 1.40f)
        paint(Color.WHITE, Paint.Style.STROKE, .55f + 5.05f * assembled, shader = arcGradient)
        drawSegment(canvas, ringMeasure, ease(.05f, .70f))
        paint(Color.WHITE, Paint.Style.STROKE, .45f, 1f - assembled, needleGradient)
        drawSegment(canvas, needleMeasure, ease(.58f, 1.10f))
        paint(Color.WHITE, alpha = assembled, shader = needleGradient)
        canvas.drawPath(needle, brush)
        paint(Color.rgb(36, 190, 178), alpha = assembled)
        canvas.drawPath(facet, brush)
        paint(Color.rgb(168, 255, 233), alpha = ease(1.13f, 1.32f))
        canvas.drawCircle(74f, 36f, 3.8f, brush)

        if (t in 2.02f..2.66f) {
            val s = ease(2.02f, 2.66f)
            val xpos = 7f + s * 98f
            val shimmer = LinearGradient(xpos - 12f, 32f, xpos + 12f, 60f,
                intArrayOf(Color.TRANSPARENT, Color.argb(210, 245, 255, 228), Color.TRANSPARENT),
                floatArrayOf(0f, .5f, 1f), Shader.TileMode.CLAMP)
            paint(Color.WHITE, Paint.Style.STROKE, 5.6f, shader = shimmer)
            canvas.drawPath(ring, brush)
            paint(Color.WHITE, shader = shimmer)
            canvas.drawPath(needle, brush)
            canvas.drawCircle(74f, 36f, 3.8f, brush)
        }
        canvas.restore()
        val a = ease(1.38f, 1.72f); val b = ease(1.78f, 2.08f)
        title(canvas, "КОНТУР", cx, height * .590f + (1f - a) * 12f * unit, 99f * unit, 9f * unit, warm, a, true)
        title(canvas, "SCOPE PRO", cx, height * .647f + (1f - b) * 8f * unit, 35f * unit, 14f * unit, muted, b, false)
        if (elapsed >= PhaseTimeline.DURATION_MS) finish()
        else if (!complete) postInvalidateOnAnimation()
    }
}
