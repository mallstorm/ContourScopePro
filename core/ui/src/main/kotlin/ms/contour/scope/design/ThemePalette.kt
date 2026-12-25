package ms.contour.scope.design

import androidx.compose.material3.ColorScheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.ui.graphics.Color

/**
 * Цветовое поле: оттенок, яркость и две явно выбираемые контрастные семьи.
 * Тёмные темы используют тёплый бежевый текст, светлые — мягкий графит.
 */
object ThemePalette {
    class Result(val tones: Tones, val scheme: ColorScheme)

    private fun hsl(h: Float, s: Float, l: Float): Color {
        val hh = ((h % 360f) + 360f) % 360f
        val c = (1f - Math.abs(2f * l - 1f)) * s
        val x = c * (1f - Math.abs((hh / 60f) % 2f - 1f))
        val m = l - c / 2f
        val (r, g, b) = when ((hh / 60f).toInt()) {
            0 -> Triple(c, x, 0f); 1 -> Triple(x, c, 0f); 2 -> Triple(0f, c, x)
            3 -> Triple(0f, x, c); 4 -> Triple(x, 0f, c); else -> Triple(c, 0f, x)
        }
        return Color(r + m, g + m, b + m)
    }

    /** Относительная яркость по WCAG. */
    fun luminance(c: Color): Float {
        fun ch(v: Float) = if (v <= 0.03928f) v / 12.92f else Math.pow(((v + 0.055f) / 1.055f).toDouble(), 2.4).toFloat()
        return 0.2126f * ch(c.red) + 0.7152f * ch(c.green) + 0.0722f * ch(c.blue)
    }

    fun contrast(a: Color, b: Color): Float {
        val la = luminance(a); val lb = luminance(b)
        return (maxOf(la, lb) + 0.05f) / (minOf(la, lb) + 0.05f)
    }

    val warmText = Color(0xFFD8CBB4)
    val warmDim = Color(0xFFB0A48E)
    private val ink = Color(0xFF282721)
    private val dimInk = Color(0xFF595247)
    private val paper = Color(0xFFF5EEDF)

    /** Two contrast families, selected explicitly. Moving within either never flips text polarity. */
    fun isDark(shade: Float) = shade < 0.5f
    fun familyBrightness(shade: Float): Float = if (isDark(shade)) (shade / 0.499f).coerceIn(0f, 1f) else ((shade - 0.5f) * 2f).coerceIn(0f, 1f)
    fun shadeFor(dark: Boolean, brightness: Float): Float =
        if (dark) brightness.coerceIn(0f, 1f) * 0.499f else 0.5f + brightness.coerceIn(0f, 1f) * 0.5f

    private fun maxBackground(fg: Color, ratio: Float) = ((luminance(fg) + 0.05f) / ratio - 0.05f).coerceIn(0f, 1f)
    private fun minBackground(fg: Color, ratio: Float) = (ratio * (luminance(fg) + 0.05f) - 0.05f).coerceIn(0f, 1f)

    // Bound luminance without changing hue or saturation. Binary search is continuous in hue.
    private fun bound(h: Float, s: Float, l: Float, min: Float = 0f, max: Float = 1f): Color {
        val original = hsl(h, s, l.coerceIn(0f, 1f))
        val lum = luminance(original)
        if (lum in min..max) return original
        val target = if (lum < min) min else max
        var low = 0f; var high = 1f
        repeat(19) {
            val mid = (low + high) / 2f
            if (luminance(hsl(h, s, mid)) < target) low = mid else high = mid
        }
        return hsl(h, s, if (lum < min) high else low)
    }

    fun swatch(h: Float): Color = hsl(h, 0.85f, 0.52f)

    /** The field uses the actual surface color, not a different decorative rainbow. */
    fun fieldColor(h: Float, dark: Boolean, brightness: Float): Color {
        val v = brightness.coerceIn(0f, 1f)
        val ceiling = minOf(maxBackground(warmText, 7.20f), maxBackground(warmDim, 4.70f))
        val floor = maxOf(minBackground(ink, 7.20f), minBackground(dimInk, 4.70f))
        val target = if (dark) .012f + (ceiling - .020f) * v else floor + (.89f - floor) * v
        // Fixed saturation within each family keeps all RGB channels monotone after sRGB quantization.
        val saturation = if (dark) .60f else .48f
        return bound(h, saturation, .5f, target, target)
    }

    fun build(hue: Float, dark: Boolean): Result = build(hue, if (dark) 0f else 1f)

    fun build(hue: Float, shade: Float): Result {
        val dark = isDark(shade)
        val v = familyBrightness(shade)
        val fg = if (dark) warmText else ink
        val dim = if (dark) warmDim else dimInk
        val bg = fieldColor(hue, dark, v)
        val surfaceSaturation = if (dark) .60f else .48f
        val surfaceLum = luminance(bg)
        val mainLimit = if (dark) minOf(maxBackground(fg, 7.20f), maxBackground(dim, 4.70f))
                        else maxOf(minBackground(fg, 7.20f), minBackground(dim, 4.70f))
        val dimLimit = if (dark) minOf(maxBackground(fg, 4.70f), maxBackground(dim, 4.70f))
                       else maxOf(minBackground(fg, 4.70f), minBackground(dim, 4.70f))
        fun surface(offset: Float, strict: Boolean = false): Color {
            val limit = if (strict) mainLimit else dimLimit
            val target = if (dark) (surfaceLum + offset * .23f).coerceIn(.005f, limit)
                         else (surfaceLum + offset).coerceIn(limit, .97f)
            return bound(hue, surfaceSaturation, .5f, target, target)
        }
        // Keep cards distinct even when the background reaches the contrast ceiling.
        val lowest = surface(if (dark) 0.028f else 0.045f, true)
        val low = surface(if (dark) 0.050f else 0.022f)
        val mid = surface(if (dark) 0.066f else -0.020f)
        val high = surface(if (dark) 0.085f else -0.040f)
        val highest = surface(if (dark) 0.105f else -0.065f)
        val variant = high
        val cardBound = if (dark) maxOf(luminance(bg), luminance(lowest)) else minOf(luminance(bg), luminance(lowest))
        val accentMin = if (dark) maxOf(4.70f * (cardBound + .05f) - .05f, minBackground(ink, 4.70f)) else 0f
        val accentMax = if (dark) 1f else minOf((cardBound + .05f)/4.70f - .05f, maxBackground(paper, 4.70f))
        fun accent(h: Float, s: Float, l: Float = if (dark) .66f else .27f) =
            bound(h, s, l, min = accentMin.coerceAtMost(1f), max = accentMax.coerceAtLeast(0f))
        fun container(h: Float, s: Float): Color = if (dark) bound(h, s, .18f + .08f*v, max = maxBackground(fg, 6.20f))
            else bound(h, s, .86f + .08f*v, min = minBackground(fg, 6.20f))
        val primary = accent(hue, .82f)
        val secondary = accent(hue, .46f)
        val tertiary = accent(hue + 35f, .69f)
        val onAccent = if (dark) ink else paper
        val error = accent(8f, .77f, if (dark) .72f else .34f)
        val initial = if (dark) darkColorScheme() else lightColorScheme()
        val scheme = initial.copy(
            primary = primary, onPrimary = onAccent, primaryContainer = container(hue, .62f), onPrimaryContainer = fg,
            secondary = secondary, onSecondary = onAccent, secondaryContainer = container(hue, .42f), onSecondaryContainer = fg,
            tertiary = tertiary, onTertiary = onAccent, tertiaryContainer = container(hue + 35f, .56f), onTertiaryContainer = fg,
            background = bg, surface = bg, onBackground = fg, onSurface = fg,
            surfaceVariant = variant, onSurfaceVariant = dim,
            outline = accent(hue, .17f, if (dark) .52f else .42f), outlineVariant = surface(if (dark) .12f else -.08f),
            surfaceContainerLowest = lowest, surfaceContainerLow = low, surfaceContainer = mid, surfaceContainerHigh = high, surfaceContainerHighest = highest,
            surfaceDim = bg, surfaceBright = highest, surfaceTint = primary,
            inverseSurface = if (dark) paper else ink, inverseOnSurface = if (dark) ink else warmText,
            inversePrimary = if (dark) bound(hue, .75f, .27f, max = maxBackground(paper, 4.70f))
                else bound(hue, .75f, .67f, min = minBackground(ink, 4.70f)),
            error = error, onError = onAccent, errorContainer = container(8f, .62f), onErrorContainer = fg
        )
        val headerStart = surface(if (dark) -.025f else .025f, true)
        val headerEnd = surface(if (dark) .005f else -.005f, true)
        fun nav(offset: Float): Color = if (dark) bound(hue, .63f, .25f + offset + .04f*v, max = maxBackground(fg, 4.70f))
            else bound(hue, .63f, .75f + offset + .04f*v, min = minBackground(fg, 4.70f))
        // Semantic sections keep their own hues, with sufficient contrast on their soft chips.
        fun soft(h: Float) = if (dark) bound(h, .48f, .16f, max = maxBackground(fg, 4.70f))
            else bound(h, .37f, .92f, min = minBackground(fg, 4.70f))
        fun semantic(h: Float, softer: Color): Color {
            val limit = if (dark) minBackground(softer, 4.70f) else maxBackground(softer, 4.70f)
            return if (dark) bound(h, .65f, .72f, min = maxOf(limit, accentMin).coerceAtMost(1f))
                   else bound(h, .72f, .30f, max = minOf(limit, accentMax).coerceAtLeast(0f))
        }
        val goodSoft = soft(152f); val warnSoft = soft(40f); val badSoft = soft(8f); val infoSoft = soft(213f)
        val siteSoft = soft(184f); val ipSoft = soft(213f); val tvSoft = soft(252f); val netSoft = soft(164f)
        val aqua = bound(hue, .78f, .58f, min = minBackground(ink, 4.70f))
        val tones = Tones(
            good = semantic(152f, goodSoft), goodSoft = goodSoft, warn = semantic(40f, warnSoft), warnSoft = warnSoft,
            bad = semantic(8f, badSoft), badSoft = badSoft, info = semantic(213f, infoSoft), infoSoft = infoSoft,
            site = semantic(184f, siteSoft), siteSoft = siteSoft, ip = semantic(213f, ipSoft), ipSoft = ipSoft,
            tv = semantic(252f, tvSoft), tvSoft = tvSoft, net = semantic(164f, netSoft), netSoft = netSoft,
            heroStart = hsl(hue, .65f, .14f), heroEnd = hsl(hue, .55f, .24f),
            headerStart = headerStart, headerEnd = headerEnd, aqua = aqua, onAqua = ink,
            tileStart = hsl(hue, .64f, .13f), tileEnd = hsl(hue, .58f, .23f),
            onHeader = fg, onHeaderDim = dim, headerAccent = primary,
            headerLine = fg.copy(alpha = .32f), headerFill = fg.copy(alpha = .06f),
            navStart = nav(.02f), navEnd = nav(-.02f), lightHeader = !dark
        )
        return Result(tones, scheme)
    }
}

enum class ThemePreset(val title: String, val hue: Float, val shade: Float) {
    GRAPHITE("Графит", 190f, 0.03f),
    PETROL("Бирюзовый", 185f, 0.38f),
    SLATE("Серо-синий", 220f, 0.55f),
    LIGHT("Светлый", 45f, 0.96f);

    fun matches(h: Float, s: Float) = kotlin.math.abs(hue - h) < 0.6f && kotlin.math.abs(shade - s) < 0.003f
}
