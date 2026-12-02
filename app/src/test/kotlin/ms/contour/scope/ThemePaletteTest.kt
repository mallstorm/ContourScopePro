package ms.contour.scope

import androidx.compose.ui.graphics.Color
import ms.contour.scope.design.ThemePalette
import org.junit.Assert.assertTrue
import org.junit.Test

/** Любой оттенок ползунка даёт читаемую палитру: контраст текста не зависит от выбранного цвета. */
class ThemePaletteTest {
    private fun check(name: String, fg: Color, bg: Color, min: Float, fail: MutableList<String>, hue: Float, dark: Boolean) {
        val c = ThemePalette.contrast(fg, bg)
        if (c < min) fail += "оттенок ${hue.toInt()}° ${if (dark) "тёмная" else "светлая"}: $name = ${"%.2f".format(c)} < $min"
    }

    @Test fun everyHueIsReadable() {
        val fail = ArrayList<String>()
        for (dark in listOf(false, true)) for (i in 0..72) {
            val h = i * 5f
            val r = ThemePalette.build(h, dark); val t = r.tones; val s = r.scheme
            check("текст на фоне", s.onBackground, s.background, 7f, fail, h, dark)
            check("текст на карточке", s.onSurface, s.surfaceContainerLowest, 7f, fail, h, dark)
            check("второстепенный текст на карточке", s.onSurfaceVariant, s.surfaceContainerLowest, 4.5f, fail, h, dark)
            check("второстепенный текст на фоне", s.onSurfaceVariant, s.background, 4.5f, fail, h, dark)
            check("акцент на карточке", s.primary, s.surfaceContainerLowest, 4.5f, fail, h, dark)
            check("текст на акценте", s.onPrimary, s.primary, 4.5f, fail, h, dark)
            check("текст на контейнере акцента", s.onPrimaryContainer, s.primaryContainer, 7f, fail, h, dark)
            check("текст на шапке (начало)", t.onHeader, t.headerStart, 7f, fail, h, dark)
            check("текст на шапке (конец)", t.onHeader, t.headerEnd, 7f, fail, h, dark)
            check("приглушённый текст шапки", t.onHeaderDim, t.headerEnd, 4.5f, fail, h, dark)
            check("значок акцента на шапке", t.headerAccent, t.headerEnd, 3f, fail, h, dark)
            check("выбранная вкладка (начало)", t.onHeader, t.navStart, 4.5f, fail, h, dark)
            check("выбранная вкладка (конец)", t.onHeader, t.navEnd, 4.5f, fail, h, dark)
            check("текст на аква-кнопке", t.onAqua, t.aqua, 4.5f, fail, h, dark)
            check("ошибка на карточке", s.error, s.surfaceContainerLowest, 3f, fail, h, dark)
        }
        assertTrue(fail.take(25).joinToString("\n"), fail.isEmpty())
    }

    @Test fun huesAreDistinct() {
        val a = ThemePalette.build(0f, false).scheme.primary; val b = ThemePalette.build(120f, false).scheme.primary; val c = ThemePalette.build(240f, false).scheme.primary
        assertTrue(a != b && b != c && a != c)
    }
}
