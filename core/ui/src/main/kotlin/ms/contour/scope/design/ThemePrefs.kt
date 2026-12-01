package ms.contour.scope.design

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue

object ThemePrefs {
    const val YELLOW = 3
    /** То же хранилище, что и SettingsStore.PREFS (проверяется тестом). */
    const val PREFS = "contour_settings_v1"
    var mode by mutableIntStateOf(0)
        private set

    fun load(context: Context) { mode = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getInt("theme_mode", 0) }
    fun set(context: Context, value: Int) {
        mode = value
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt("theme_mode", value).apply()
    }
}
