package ms.contour.scope.design

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.setValue

/** Оформление задают два ползунка: оттенок (0…360°) и фон (0 — тёмный, 1 — светлый). Фиксированных тем нет. */
object ThemePrefs {
    const val HUE_DEFAULT = 48f
    /** Старые «Светлое», «Тёмное» и «Как в системе» были бирюзовыми. */
    const val HUE_TEAL = 190f
    /** То же хранилище, что и SettingsStore.PREFS (проверяется тестом). */
    const val PREFS = "contour_settings_v1"
    var hue by mutableFloatStateOf(HUE_DEFAULT)
        private set
    /** Фон 0…1: левее середины палитра тёмная, правее — светлая. */
    var shade by mutableFloatStateOf(1f)
        private set
    val dark: Boolean get() = shade < 0.5f

    fun load(context: Context) {
        val p = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        if (p.contains("theme_shade")) {
            hue = p.getFloat("theme_hue", HUE_DEFAULT).coerceIn(0f, 360f)
            shade = p.getFloat("theme_shade", 1f).coerceIn(0f, 1f)
            return
        }
        // Переход со старых тем: запоминаем близкое по виду сочетание.
        val mode = p.getInt("theme_mode", 0)
        hue = when (mode) { 3 -> HUE_DEFAULT; 4 -> p.getFloat("theme_hue", HUE_DEFAULT).coerceIn(0f, 360f); else -> HUE_TEAL }
        shade = if (mode == 2 || (mode == 4 && p.getBoolean("theme_custom_dark", false))) 0f else 1f
        save(context)
    }

    private fun save(context: Context) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putFloat("theme_hue", hue).putFloat("theme_shade", shade).apply()
    }

    /** [save] = false — во время перетаскивания: цвет меняется сразу, в память пишется при отпускании. */
    fun setHue(context: Context, value: Float, save: Boolean = true) { hue = value.coerceIn(0f, 360f); if (save) save(context) }

    fun setShade(context: Context, value: Float, save: Boolean = true) { shade = value.coerceIn(0f, 1f); if (save) save(context) }
}
