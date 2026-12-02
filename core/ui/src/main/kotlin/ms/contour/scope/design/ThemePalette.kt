package ms.contour.scope.design

import androidx.compose.material3.ColorScheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.ui.graphics.Color

/**
 * Оформление «свой оттенок»: вся палитра строится из одного числа — оттенка 0…360° (красный → жёлтый → зелёный → бирюзовый → синий → фиолетовый → пурпурный).
 * Светлота и насыщенность подобраны так, чтобы контраст текста не зависел от оттенка: акценты поднимаются по яркости, пока на них читается тёмный текст.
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

    /** Повышает светлоту, пока цвет не станет достаточно ярким для тёмного текста поверх. */
    private fun lift(h: Float, s: Float, l: Float, minLuminance: Float): Color {
        var light = l
        var c = hsl(h, s, light)
        while (luminance(c) < minLuminance && light < 0.92f) { light += 0.02f; c = hsl(h, s, light) }
        return c
    }

    /** Яркий образец оттенка для ползунка и превью. */
    fun swatch(h: Float): Color = hsl(h, 0.85f, 0.52f)

    fun build(hue: Float, dark: Boolean): Result = if (dark) dark(hue) else light(hue)

    private fun light(h: Float): Result {
        val base = YellowTones
        val onHeader = hsl(h, 0.55f, 0.11f)
        val tones = Tones(
            good = base.good, goodSoft = base.goodSoft, warn = base.warn, warnSoft = base.warnSoft, bad = base.bad, badSoft = base.badSoft,
            info = base.info, infoSoft = hsl(h, 0.28f, 0.90f), site = base.site, siteSoft = hsl(h, 0.30f, 0.89f), ip = base.ip, ipSoft = hsl(h, 0.25f, 0.90f),
            tv = base.tv, tvSoft = hsl(h, 0.22f, 0.91f), net = base.net, netSoft = hsl(h, 0.28f, 0.89f),
            heroStart = hsl(h, 0.70f, 0.20f), heroEnd = hsl(h, 0.60f, 0.30f),
            headerStart = hsl(h, 0.62f, 0.92f), headerEnd = hsl(h, 0.58f, 0.82f), aqua = lift(h, 0.62f, 0.52f, 0.34f), onAqua = hsl(h, 0.80f, 0.10f),
            tileStart = hsl(h, 0.72f, 0.21f), tileEnd = hsl(h, 0.58f, 0.32f),
            onHeader = onHeader, onHeaderDim = hsl(h, 0.35f, 0.26f),
            headerAccent = hsl(h, 0.85f, 0.22f), headerLine = onHeader.copy(alpha = 0.35f), headerFill = Color.White.copy(alpha = 0.35f),
            navStart = lift(h, 0.60f, 0.60f, 0.36f), navEnd = lift(h, 0.60f, 0.54f, 0.30f), lightHeader = true
        )
        val scheme = lightColorScheme(
            primary = hsl(h, 0.72f, 0.26f), onPrimary = Color.White, primaryContainer = hsl(h, 0.62f, 0.86f), onPrimaryContainer = hsl(h, 0.85f, 0.11f),
            secondary = hsl(h, 0.28f, 0.34f), onSecondary = Color.White, secondaryContainer = hsl(h, 0.40f, 0.88f), onSecondaryContainer = hsl(h, 0.55f, 0.12f),
            tertiary = hsl(h + 35f, 0.55f, 0.30f), onTertiary = Color.White, tertiaryContainer = hsl(h + 35f, 0.55f, 0.88f), onTertiaryContainer = hsl(h + 35f, 0.75f, 0.12f),
            background = hsl(h, 0.45f, 0.94f), onBackground = hsl(h, 0.40f, 0.13f), surface = hsl(h, 0.45f, 0.94f), onSurface = hsl(h, 0.40f, 0.13f),
            surfaceVariant = hsl(h, 0.32f, 0.89f), onSurfaceVariant = hsl(h, 0.22f, 0.32f), outline = hsl(h, 0.16f, 0.50f), outlineVariant = hsl(h, 0.28f, 0.82f),
            surfaceContainerLowest = hsl(h, 0.60f, 0.985f), surfaceContainerLow = hsl(h, 0.50f, 0.965f), surfaceContainer = hsl(h, 0.40f, 0.92f),
            surfaceContainerHigh = hsl(h, 0.38f, 0.89f), surfaceContainerHighest = hsl(h, 0.36f, 0.85f),
            error = base.bad, errorContainer = base.badSoft, onErrorContainer = Color(0xFF410002)
        )
        return Result(tones, scheme)
    }

    private fun dark(h: Float): Result {
        val base = DarkTonesPublic
        val onHeader = hsl(h, 0.30f, 0.92f)
        val tones = Tones(
            good = base.good, goodSoft = base.goodSoft, warn = base.warn, warnSoft = base.warnSoft, bad = base.bad, badSoft = base.badSoft,
            info = base.info, infoSoft = hsl(h, 0.30f, 0.17f), site = base.site, siteSoft = hsl(h, 0.32f, 0.16f), ip = base.ip, ipSoft = hsl(h, 0.28f, 0.17f),
            tv = base.tv, tvSoft = hsl(h, 0.26f, 0.18f), net = base.net, netSoft = hsl(h, 0.30f, 0.16f),
            heroStart = hsl(h, 0.65f, 0.14f), heroEnd = hsl(h, 0.55f, 0.24f),
            headerStart = hsl(h, 0.55f, 0.07f), headerEnd = hsl(h, 0.50f, 0.15f), aqua = lift(h, 0.80f, 0.58f, 0.34f), onAqua = hsl(h, 0.80f, 0.10f),
            tileStart = hsl(h, 0.60f, 0.12f), tileEnd = hsl(h, 0.55f, 0.22f),
            onHeader = onHeader, onHeaderDim = hsl(h, 0.18f, 0.74f),
            headerAccent = lift(h, 0.85f, 0.60f, 0.34f), headerLine = Color.White.copy(alpha = 0.30f), headerFill = Color.White.copy(alpha = 0.06f),
            navStart = hsl(h, 0.55f, 0.30f), navEnd = hsl(h, 0.55f, 0.24f), lightHeader = false
        )
        val scheme = darkColorScheme(
            primary = lift(h, 0.70f, 0.66f, 0.30f), onPrimary = hsl(h, 0.85f, 0.10f), primaryContainer = hsl(h, 0.55f, 0.24f), onPrimaryContainer = hsl(h, 0.40f, 0.90f),
            secondary = hsl(h, 0.28f, 0.76f), onSecondary = hsl(h, 0.50f, 0.12f), secondaryContainer = hsl(h, 0.30f, 0.26f), onSecondaryContainer = hsl(h, 0.40f, 0.90f),
            tertiary = hsl(h + 35f, 0.55f, 0.74f), onTertiary = hsl(h + 35f, 0.60f, 0.12f), tertiaryContainer = hsl(h + 35f, 0.45f, 0.28f), onTertiaryContainer = hsl(h + 35f, 0.40f, 0.90f),
            background = hsl(h, 0.35f, 0.075f), onBackground = hsl(h, 0.18f, 0.90f), surface = hsl(h, 0.35f, 0.075f), onSurface = hsl(h, 0.18f, 0.90f),
            surfaceVariant = hsl(h, 0.22f, 0.20f), onSurfaceVariant = hsl(h, 0.14f, 0.74f), outline = hsl(h, 0.10f, 0.52f), outlineVariant = hsl(h, 0.22f, 0.22f),
            surfaceContainerLowest = hsl(h, 0.35f, 0.115f), surfaceContainerLow = hsl(h, 0.33f, 0.14f), surfaceContainer = hsl(h, 0.32f, 0.165f),
            surfaceContainerHigh = hsl(h, 0.30f, 0.20f), surfaceContainerHighest = hsl(h, 0.28f, 0.25f),
            error = base.bad, errorContainer = base.badSoft, onErrorContainer = Color(0xFFFFDAD5)
        )
        return Result(tones, scheme)
    }
}
