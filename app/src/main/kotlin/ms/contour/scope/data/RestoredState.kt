package ms.contour.scope.data

import android.content.Context
import android.util.Log
import androidx.work.*
import ms.contour.scope.site.SiteMonitor
import ms.contour.scope.tv.TvCheckWorker
import ms.contour.scope.tv.TvStore
import ms.contour.scope.tv.TvViewModel
import ms.contour.scope.design.ThemePrefs
import java.util.concurrent.TimeUnit

/** Refresh process caches and reconcile persisted monitoring choices after import/startup. */
object RestoredState {
    @JvmField val TOOL_ROUTES_PREFS = ms.contour.scope.uce.ToolRoutes.PREFS

    @JvmStatic fun validToolRoute(key: String, value: Any?): Boolean =
        value is String && ms.contour.scope.uce.RoutedArea.entries.any { it.name == key } &&
            ms.contour.scope.uce.NetworkRoute.entries.any { it.name == value }

    /** Backup import has replaced the preferences; do not redispatch or restart transports. */
    @JvmStatic fun reloadToolRoutes(context: Context) =
        ms.contour.scope.uce.ToolRoutes.reloadPreferences(context)

    @JvmStatic fun exportRouteCards(context:Context) = ms.contour.scope.uce.PortableRouteCards.export(context)
    @JvmStatic fun validateRouteCards(raw:org.json.JSONArray) { ms.contour.scope.uce.PortableRouteCards.validate(raw) }
    @JvmStatic fun prepareRouteRestore(context:Context,raw:org.json.JSONArray) =
        ms.contour.scope.uce.PortableRouteCards.prepare(context,raw)

    @JvmStatic fun reload(context: Context) {
        ThemePrefs.load(context)
        ms.contour.scope.design.UiPrefs.load(context)
        TvViewModel.externalChange++
        try {
            SiteMonitor.reschedule(context)
            ms.contour.scope.satellite.DishFeeds.configure(context)
            TvStore.load(context)
            val manager = WorkManager.getInstance(context)
            if (TvStore.autoCheck) manager.enqueueUniquePeriodicWork("tv-check", ExistingPeriodicWorkPolicy.KEEP,
                PeriodicWorkRequestBuilder<TvCheckWorker>(24, TimeUnit.HOURS)
                    .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.UNMETERED).build()).build())
            else manager.cancelUniqueWork("tv-check")
        } catch (e: IllegalStateException) {
            // WorkManager may not be initialized in isolated tests; retry on the next app startup.
            Log.w("ContourScope", "Monitoring schedules will be reconciled at startup", e)
        }
    }
}
