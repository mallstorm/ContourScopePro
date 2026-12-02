package ms.contour.scope.design

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

object ThemePrefs {
    const val YELLOW = 3
    /** «Свой оттенок»: палитра строится из [hue] (см. ThemePalette). */
    const val CUSTOM = 4
    const val HUE_DEFAULT = 48f
    /** То же хранилище, что и SettingsStore.PREFS (проверяется тестом). */
    const val PREFS = "contour_settings_v1"
    var mode by mutableIntStateOf(0)
        private set
    /** Оттенок 0…360°. */
    var hue by mutableFloatStateOf(HUE_DEFAULT)
        private set
    var customDark by mutableStateOf(false)
        private set

    fun load(context: Context) {
        val p = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        mode = p.getInt("theme_mode", 0)
        hue = p.getFloat("theme_hue", HUE_DEFAULT).coerceIn(0f, 360f)
        customDark = p.getBoolean("theme_custom_dark", false)
    }

    fun set(context: Context, value: Int) {
        mode = value
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt("theme_mode", value).apply()
    }

    /** Ползунок оттенка: сразу включает режим «свой оттенок». */
    fun setHue(context: Context, value: Float, save: Boolean = true) {
        hue = value.coerceIn(0f, 360f)
        mode = CUSTOM
        if (save) context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putFloat("theme_hue", hue).putInt("theme_mode", CUSTOM).apply()
    }

    fun setCustomDark(context: Context, dark: Boolean) {
        customDark = dark; mode = CUSTOM
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean("theme_custom_dark", dark).putInt("theme_mode", CUSTOM).apply()
    }
}
