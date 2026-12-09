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

    /**
     * Плавный переход от тёмной палитры ([shade] = 0) к светлой (1): фоны, карточки и шапка смешиваются по цвету,
     * а текст и акценты на каждом шаге берутся из тех вариантов, что читаются лучше всего на получившемся фоне.
     */
    fun build(hue: Float, shade: Float): Result {
        val t = shade.coerceIn(0f, 1f)
        if (t <= 0f) return dark(hue)
        if (t >= 1f) return light(hue)
        val l = light(hue); val d = dark(hue)
        val ls = l.scheme; val ds = d.scheme; val lt = l.tones; val dt = d.tones
        fun mx(a: Color, b: Color) = androidx.compose.ui.graphics.lerp(b, a, t)
        val ink = hsl(hue, 0.30f, 0.04f); val paper = hsl(hue, 0.20f, 0.98f)
        fun pick(a: Color, b: Color, c: Color = a, d: Color = b, on: List<Color>): Color = listOf(a, b, c, d).maxByOrNull { x -> on.minOf { contrast(x, it) } }!!
        val background = mx(ls.background, ds.background)
        val lowest = mx(ls.surfaceContainerLowest, ds.surfaceContainerLowest)
        val variant = mx(ls.surfaceVariant, ds.surfaceVariant)
        val highest = mx(ls.surfaceContainerHighest, ds.surfaceContainerHighest)
        val cards = listOf(background, lowest)
        val primaryContainer = mx(ls.primaryContainer, ds.primaryContainer)
        val secondaryContainer = mx(ls.secondaryContainer, ds.secondaryContainer)
        val tertiaryContainer = mx(ls.tertiaryContainer, ds.tertiaryContainer)
        val errorContainer = mx(ls.errorContainer, ds.errorContainer)
        val primary = pick(ls.primary, ds.primary, ink, paper, on = cards)
        val secondary = pick(ls.secondary, ds.secondary, ink, paper, on = cards)
        val tertiary = pick(ls.tertiary, ds.tertiary, ink, paper, on = cards)
        val scheme = ls.copy(
            primary = primary, onPrimary = pick(ls.onPrimary, ds.onPrimary, ink, paper, on = listOf(primary)),
            primaryContainer = primaryContainer, onPrimaryContainer = pick(ls.onPrimaryContainer, ds.onPrimaryContainer, ink, paper, on = listOf(primaryContainer)),
            secondary = secondary, onSecondary = pick(ls.onSecondary, ds.onSecondary, ink, paper, on = listOf(secondary)),
            secondaryContainer = secondaryContainer, onSecondaryContainer = pick(ls.onSecondaryContainer, ds.onSecondaryContainer, ink, paper, on = listOf(secondaryContainer)),
            tertiary = tertiary, onTertiary = pick(ls.onTertiary, ds.onTertiary, ink, paper, on = listOf(tertiary)),
            tertiaryContainer = tertiaryContainer, onTertiaryContainer = pick(ls.onTertiaryContainer, ds.onTertiaryContainer, ink, paper, on = listOf(tertiaryContainer)),
            background = background, surface = background,
            onBackground = pick(ls.onBackground, ds.onBackground, ink, paper, on = listOf(background, lowest, highest)),
            onSurface = pick(ls.onSurface, ds.onSurface, ink, paper, on = listOf(background, lowest, highest)),
            surfaceVariant = variant, onSurfaceVariant = pick(ls.onSurfaceVariant, ds.onSurfaceVariant, ink, paper, on = listOf(background, lowest, variant)),
            outline = mx(ls.outline, ds.outline), outlineVariant = mx(ls.outlineVariant, ds.outlineVariant),
            surfaceContainerLowest = lowest, surfaceContainerLow = mx(ls.surfaceContainerLow, ds.surfaceContainerLow), surfaceContainer = mx(ls.surfaceContainer, ds.surfaceContainer),
            surfaceContainerHigh = mx(ls.surfaceContainerHigh, ds.surfaceContainerHigh), surfaceContainerHighest = highest,
            error = pick(ls.error, ds.error, Color(0xFF7A140B), Color(0xFFFFB4AA), on = cards), errorContainer = errorContainer,
            onErrorContainer = pick(ls.onErrorContainer, ds.onErrorContainer, ink, paper, on = listOf(errorContainer))
        )
        fun accent(a: Color, b: Color, soft: Color) = pick(a, b, on = listOf(soft, lowest))
        val goodSoft = mx(lt.goodSoft, dt.goodSoft); val warnSoft = mx(lt.warnSoft, dt.warnSoft); val badSoft = mx(lt.badSoft, dt.badSoft)
        val infoSoft = mx(lt.infoSoft, dt.infoSoft); val siteSoft = mx(lt.siteSoft, dt.siteSoft); val ipSoft = mx(lt.ipSoft, dt.ipSoft)
        val tvSoft = mx(lt.tvSoft, dt.tvSoft); val netSoft = mx(lt.netSoft, dt.netSoft)
        var headerStart = mx(lt.headerStart, dt.headerStart); var headerEnd = mx(lt.headerEnd, dt.headerEnd)
        var navStart = mx(lt.navStart, dt.navStart); var navEnd = mx(lt.navEnd, dt.navEnd)
        var onHeaderBg = listOf(headerStart, headerEnd, navStart, navEnd)
        fun headerInk(on: List<Color>) = listOf(lt.onHeader, dt.onHeader, ink, paper, Color.Black, Color.White)
            .maxByOrNull { candidate -> on.minOf { contrast(candidate, it) } }!!
        var headerText = headerInk(onHeaderBg)
        // Header and dock share one foreground. Around the transition their
        // surfaces can straddle the light/dark threshold; flatten only then.
        if (onHeaderBg.minOf { contrast(headerText, it) } < 4.5f) {
            val sharedSurface = androidx.compose.ui.graphics.lerp(headerStart, headerEnd, 0.5f)
            headerStart = sharedSurface; headerEnd = sharedSurface
            navStart = sharedSurface; navEnd = sharedSurface
            onHeaderBg = listOf(sharedSurface)
            headerText = headerInk(onHeaderBg)
        }
        val aqua = mx(lt.aqua, dt.aqua)
        val lightHeader = luminance(headerStart) > 0.35f
        val tones = Tones(
            good = accent(lt.good, dt.good, goodSoft), goodSoft = goodSoft, warn = accent(lt.warn, dt.warn, warnSoft), warnSoft = warnSoft,
            bad = accent(lt.bad, dt.bad, badSoft), badSoft = badSoft, info = accent(lt.info, dt.info, infoSoft), infoSoft = infoSoft,
            site = accent(lt.site, dt.site, siteSoft), siteSoft = siteSoft, ip = accent(lt.ip, dt.ip, ipSoft), ipSoft = ipSoft,
            tv = accent(lt.tv, dt.tv, tvSoft), tvSoft = tvSoft, net = accent(lt.net, dt.net, netSoft), netSoft = netSoft,
            heroStart = mx(lt.heroStart, dt.heroStart), heroEnd = mx(lt.heroEnd, dt.heroEnd),
            headerStart = headerStart, headerEnd = headerEnd, aqua = aqua, onAqua = pick(lt.onAqua, dt.onAqua, ink, paper, on = listOf(aqua)),
            tileStart = mx(lt.tileStart, dt.tileStart), tileEnd = mx(lt.tileEnd, dt.tileEnd),
            onHeader = headerText,
            onHeaderDim = pick(lt.onHeaderDim, dt.onHeaderDim, ink, paper, on = listOf(headerEnd)),
            headerAccent = pick(lt.headerAccent, dt.headerAccent, ink, paper, on = listOf(headerEnd)),
            headerLine = (if (lightHeader) ink else Color.White).copy(alpha = 0.32f),
            headerFill = Color.White.copy(alpha = if (lightHeader) 0.35f else 0.06f),
            navStart = navStart, navEnd = navEnd, lightHeader = lightHeader
        )
        return Result(tones, scheme)
    }

    private fun light(h: Float): Result {
        val base = YellowTones
        val onHeader = hsl(h, 0.55f, 0.11f)
        val tones = Tones(
            good = base.good, goodSoft = base.goodSoft, warn = base.warn, warnSoft = base.warnSoft, bad = base.bad, badSoft = base.badSoft,
            info = base.info, infoSoft = hsl(h, 0.28f, 0.90f), site = base.site, siteSoft = hsl(h, 0.30f, 0.89f), ip = base.ip, ipSoft = hsl(h, 0.25f, 0.90f),
            tv = base.tv, tvSoft = hsl(h, 0.22f, 0.91f), net = base.net, netSoft = hsl(h, 0.28f, 0.89f),
            heroStart = hsl(h, 0.70f, 0.20f), heroEnd = hsl(h, 0.60f, 0.30f),
            headerStart = hsl(h, 0.18f, 0.95f), headerEnd = hsl(h, 0.18f, 0.89f), aqua = lift(h, 0.62f, 0.52f, 0.34f), onAqua = hsl(h, 0.80f, 0.10f),
            tileStart = hsl(h, 0.72f, 0.21f), tileEnd = hsl(h, 0.58f, 0.32f),
            onHeader = onHeader, onHeaderDim = hsl(h, 0.35f, 0.26f),
            headerAccent = hsl(h, 0.85f, 0.22f), headerLine = onHeader.copy(alpha = 0.35f), headerFill = Color.White.copy(alpha = 0.35f),
            navStart = lift(h, 0.60f, 0.60f, 0.36f), navEnd = lift(h, 0.60f, 0.54f, 0.30f), lightHeader = true
        )
        val scheme = lightColorScheme(
            primary = hsl(h, 0.72f, 0.26f), onPrimary = Color.White, primaryContainer = hsl(h, 0.62f, 0.86f), onPrimaryContainer = hsl(h, 0.85f, 0.11f),
            secondary = hsl(h, 0.28f, 0.34f), onSecondary = Color.White, secondaryContainer = hsl(h, 0.40f, 0.88f), onSecondaryContainer = hsl(h, 0.55f, 0.12f),
            tertiary = hsl(h + 35f, 0.55f, 0.30f), onTertiary = Color.White, tertiaryContainer = hsl(h + 35f, 0.55f, 0.88f), onTertiaryContainer = hsl(h + 35f, 0.75f, 0.12f),
            background = hsl(h, 0.14f, 0.94f), onBackground = hsl(h, 0.40f, 0.13f), surface = hsl(h, 0.14f, 0.94f), onSurface = hsl(h, 0.40f, 0.13f),
            surfaceVariant = hsl(h, 0.13f, 0.89f), onSurfaceVariant = hsl(h, 0.22f, 0.32f), outline = hsl(h, 0.16f, 0.50f), outlineVariant = hsl(h, 0.12f, 0.82f),
            surfaceContainerLowest = hsl(h, 0.18f, 0.985f), surfaceContainerLow = hsl(h, 0.15f, 0.965f), surfaceContainer = hsl(h, 0.14f, 0.92f),
            surfaceContainerHigh = hsl(h, 0.13f, 0.89f), surfaceContainerHighest = hsl(h, 0.12f, 0.85f),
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
            headerStart = hsl(h, 0.18f, 0.07f), headerEnd = hsl(h, 0.18f, 0.15f), aqua = lift(h, 0.80f, 0.58f, 0.34f), onAqua = hsl(h, 0.80f, 0.10f),
            tileStart = hsl(h, 0.60f, 0.12f), tileEnd = hsl(h, 0.55f, 0.22f),
            onHeader = onHeader, onHeaderDim = hsl(h, 0.18f, 0.74f),
            headerAccent = lift(h, 0.85f, 0.60f, 0.34f), headerLine = Color.White.copy(alpha = 0.30f), headerFill = Color.White.copy(alpha = 0.06f),
            navStart = hsl(h, 0.55f, 0.26f), navEnd = hsl(h, 0.55f, 0.21f), lightHeader = false
        )
        val scheme = darkColorScheme(
            primary = lift(h, 0.70f, 0.66f, 0.30f), onPrimary = hsl(h, 0.85f, 0.10f), primaryContainer = hsl(h, 0.55f, 0.20f), onPrimaryContainer = hsl(h, 0.40f, 0.94f),
            secondary = hsl(h, 0.28f, 0.76f), onSecondary = hsl(h, 0.50f, 0.12f), secondaryContainer = hsl(h, 0.30f, 0.26f), onSecondaryContainer = hsl(h, 0.40f, 0.90f),
            tertiary = hsl(h + 35f, 0.55f, 0.74f), onTertiary = hsl(h + 35f, 0.60f, 0.12f), tertiaryContainer = hsl(h + 35f, 0.45f, 0.28f), onTertiaryContainer = hsl(h + 35f, 0.40f, 0.90f),
            background = hsl(h, 0.13f, 0.075f), onBackground = hsl(h, 0.18f, 0.90f), surface = hsl(h, 0.13f, 0.075f), onSurface = hsl(h, 0.18f, 0.90f),
            surfaceVariant = hsl(h, 0.13f, 0.20f), onSurfaceVariant = hsl(h, 0.14f, 0.74f), outline = hsl(h, 0.10f, 0.52f), outlineVariant = hsl(h, 0.13f, 0.22f),
            surfaceContainerLowest = hsl(h, 0.15f, 0.115f), surfaceContainerLow = hsl(h, 0.15f, 0.14f), surfaceContainer = hsl(h, 0.14f, 0.165f),
            surfaceContainerHigh = hsl(h, 0.13f, 0.20f), surfaceContainerHighest = hsl(h, 0.12f, 0.25f),
            error = base.bad, errorContainer = base.badSoft, onErrorContainer = Color(0xFFFFDAD5)
        )
        return Result(tones, scheme)
    }
}
