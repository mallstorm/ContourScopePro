package ms.contour.scope.anon

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.widget.RemoteViews
import ms.contour.scope.R

/** A launcher entry point, not a browser or a background connection monitor. */
class PrivateBrowserWidget : AppWidgetProvider() {
    override fun onUpdate(context: Context, manager: AppWidgetManager, ids: IntArray) {
        for (id in ids) {
            val view = RemoteViews(context.packageName, R.layout.private_browser_widget)
            view.setOnClickPendingIntent(R.id.private_widget_tor, launch(context, TOR, 2811))
            view.setOnClickPendingIntent(R.id.private_widget_i2p, launch(context, I2P, 2812))
            view.setOnClickPendingIntent(R.id.private_widget_web, launch(context, WEB, 2813))
            manager.updateAppWidget(id, view)
        }
    }

    companion object {
        const val WEB = "web"
        const val TOR = "tor"
        const val I2P = "i2p"

        fun intent(context: Context, mode: String): Intent {
            val target = when (mode) {
                WEB -> "WebBrowserActivity"
                TOR -> "TorBrowserActivity"
                I2P -> "I2pBrowserActivity"
                else -> error("Unknown browser route")
            }
            return Intent().setClassName(context, "ms.contour.scope.anon.browser.$target")
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }

        private fun launch(context: Context, mode: String, requestCode: Int): PendingIntent =
            PendingIntent.getActivity(context, requestCode, intent(context, mode),
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)

        /** True means the launcher accepted the request, not that the user placed the widget. */
        fun requestPin(context: Context): Boolean {
            val manager = AppWidgetManager.getInstance(context)
            if (!manager.isRequestPinAppWidgetSupported) return false
            return runCatching { manager.requestPinAppWidget(ComponentName(context, PrivateBrowserWidget::class.java), null, null) }
                .getOrDefault(false)
        }
    }
}
