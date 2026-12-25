package ms.contour.scope.vpn.session

import android.content.Context

/** Persistent user intent only. Does not depend on a particular service or feature implementation. */
object VpnRestoreStore {
    const val DPI_PREFS = "dpi_bypass"
    const val DPI_AUTOSTART = "autostart"
    private const val ROUTES_PREFS = "app_route_autostart"
    private const val ROUTES_WANTED = "wanted"
    fun dpiPrefs(context: Context) = context.getSharedPreferences(DPI_PREFS, Context.MODE_PRIVATE)
    fun dpiWanted(context: Context) = dpiPrefs(context).getBoolean(DPI_AUTOSTART, false)
    fun setDpiWanted(context: Context, enabled: Boolean) {
        dpiPrefs(context).edit().putBoolean(DPI_AUTOSTART, enabled).commit()
    }
    fun routesWanted(context: Context) =
        context.getSharedPreferences(ROUTES_PREFS, Context.MODE_PRIVATE).getBoolean(ROUTES_WANTED, false)
    fun setRoutesWanted(context: Context, enabled: Boolean) {
        context.getSharedPreferences(ROUTES_PREFS, Context.MODE_PRIVATE).edit().putBoolean(ROUTES_WANTED, enabled).commit()
    }
}
