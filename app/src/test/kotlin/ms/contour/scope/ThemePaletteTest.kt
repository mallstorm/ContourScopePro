package ms.contour.scope

import androidx.compose.ui.graphics.Color
import ms.contour.scope.design.ThemePalette
import org.junit.Assert.assertTrue
import org.junit.Assert.assertEquals
import ms.contour.scope.design.ThemePreset
import org.junit.Test

/** Любой оттенок ползунка даёт читаемую палитру: контраст текста не зависит от выбранного цвета. */
class ThemePaletteTest {
    private fun check(name: String, fg: Color, bg: Color, wanted: Float, fail: MutableList<String>, hue: Float, dark: Boolean, mid: Boolean = false) {
        val c = ThemePalette.contrast(fg, bg)
        // Explicit contrast families must meet the same limits throughout the field.
        val min = wanted
        if (c < min) fail += "оттенок ${hue.toInt()}° ${if (dark) "тёмная" else "светлая"}: $name = ${"%.2f".format(c)} < $min"
    }

    @Test fun everyHueIsReadable() {
        val fail = ArrayList<String>()
        for (step in 0..10) for (i in 0..36) {
            val h = i * 10f; val sh = step / 10f; val dark = sh < 0.5f
            val r = ThemePalette.build(h, sh); val t = r.tones; val s = r.scheme
            check("текст на фоне", s.onBackground, s.background, 7f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на карточке", s.onSurface, s.surfaceContainerLowest, 7f, fail, h, dark, sh in 0.2f..0.8f)
            check("второстепенный текст на карточке", s.onSurfaceVariant, s.surfaceContainerLowest, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("второстепенный текст на фоне", s.onSurfaceVariant, s.background, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("акцент на карточке", s.primary, s.surfaceContainerLowest, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на акценте", s.onPrimary, s.primary, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на контейнере акцента", s.onPrimaryContainer, s.primaryContainer, 6f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на шапке (начало)", t.onHeader, t.headerStart, 7f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на шапке (конец)", t.onHeader, t.headerEnd, 7f, fail, h, dark, sh in 0.2f..0.8f)
            check("приглушённый текст шапки", t.onHeaderDim, t.headerEnd, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("значок акцента на шапке", t.headerAccent, t.headerEnd, 3f, fail, h, dark, sh in 0.2f..0.8f)
            check("выбранная вкладка (начало)", t.onHeader, t.navStart, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("выбранная вкладка (конец)", t.onHeader, t.navEnd, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("текст на аква-кнопке", t.onAqua, t.aqua, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
            check("ошибка на карточке", s.error, s.surfaceContainerLowest, 4.5f, fail, h, dark, sh in 0.2f..0.8f)
        }
        System.getProperty("contour.ui.snapshots")?.let { java.io.File(it, "theme-failures.txt").apply { parentFile?.mkdirs() }.writeText(fail.groupBy { it.substringAfter(": ").substringBefore(" =") }.entries.joinToString("\n") { (k, v) -> "$k x${v.size}: ${v.take(6).joinToString(" | ")}" }) }
        assertTrue(fail.take(25).joinToString("\n"), fail.isEmpty())
    }

    @Test fun huesAreDistinct() {
        val a = ThemePalette.build(0f, false).scheme.primary; val b = ThemePalette.build(120f, false).scheme.primary; val c = ThemePalette.build(240f, false).scheme.primary
        assertTrue(a != b && b != c && a != c)
    }
    @Test fun darkAlwaysUsesBeigeAndLightAlwaysUsesInk() {
        val lightInk = ThemePalette.build(0f, 1f).scheme.onBackground
        for (dark in listOf(true, false)) for (h in 0..360 step 15) for (i in 0..100) {
            val shade = ThemePalette.shadeFor(dark, i / 100f)
            assertEquals(dark, ThemePalette.isDark(shade))
            val palette = ThemePalette.build(h.toFloat(), shade)
            val expected = if (dark) ThemePalette.warmText else lightInk
            assertEquals(expected, palette.scheme.onBackground)
            assertEquals(expected, palette.scheme.onSurface)
            assertEquals(expected, palette.tones.onHeader)
            assertTrue(ThemePalette.contrast(expected, palette.scheme.background) >= 7f)
            assertTrue(ThemePalette.contrast(palette.scheme.onSurfaceVariant, palette.scheme.surfaceVariant) >= 4.5f)
            assertTrue(ThemePalette.contrast(palette.scheme.onPrimary, palette.scheme.primary) >= 4.5f)
        }
    }

    @Test fun brightnessIsMonotonicAndFieldMatchesActualBackground() {
        for (preset in ThemePreset.entries) assertTrue(preset.matches(preset.hue, preset.shade))
        for (dark in listOf(true, false)) for (h in 0..360 step 15) {
            var previous = -1f
            var distinct = 0
            for (i in 0..40) {
                val b = i / 40f
                val shade = ThemePalette.shadeFor(dark, b)
                val field = ThemePalette.fieldColor(h.toFloat(), dark, ThemePalette.familyBrightness(shade))
                assertEquals(field, ThemePalette.build(h.toFloat(), shade).scheme.background)
                val l = ThemePalette.luminance(field)
                assertTrue("brightness reversed at hue $h, $dark, $i", l + .00001f >= previous)
                if (l > previous + .00001f) distinct++
                previous = l
            }
            assertTrue("brightness has too few steps: $h $dark $distinct", distinct >= 18)
        }
    }
}
