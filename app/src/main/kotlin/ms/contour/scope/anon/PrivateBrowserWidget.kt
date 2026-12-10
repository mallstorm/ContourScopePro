package ms.contour.scope.anon

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.drawable.Icon
import android.os.Build
import android.widget.RemoteViews
import ms.contour.scope.R

/** A launcher entry point, not a browser or a background connection monitor. */
class PrivateBrowserWidget : AppWidgetProvider() {
    override fun onUpdate(context: Context, manager: AppWidgetManager, ids: IntArray) {
        for (id in ids) {
            val view = RemoteViews(context.packageName, R.layout.private_browser_widget)
            view.setOnClickPendingIntent(R.id.private_widget_open, PendingIntent.getActivity(
                context, 2813, entryIntent(context), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            ))
            manager.updateAppWidget(id, view)
        }
    }

    enum class PinResult { SHORTCUT, COMPACT_WIDGET, MANUAL }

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

        private const val SHORTCUT_ID = "contour-browser"

        /** Home opens the browser directly. Route selection is in the browser toolbar. */
        fun entryIntent(context: Context): Intent =
            intent(context, WEB).setAction(Intent.ACTION_VIEW)

        fun requestHomeEntry(context: Context): PinResult {
            if (Build.VERSION.SDK_INT >= 26 && requestShortcut(context)) return PinResult.SHORTCUT
            if (Build.VERSION.SDK_INT >= 26) {
                val manager = AppWidgetManager.getInstance(context)
                val requested = runCatching {
                    manager.isRequestPinAppWidgetSupported &&
                        manager.requestPinAppWidget(ComponentName(context, PrivateBrowserWidget::class.java), null, null)
                }.getOrDefault(false)
                if (requested) return PinResult.COMPACT_WIDGET
            }
            return PinResult.MANUAL
        }

        @android.annotation.TargetApi(26)
        private fun requestShortcut(context: Context): Boolean = runCatching {
            val manager = context.getSystemService(ShortcutManager::class.java) ?: return false
            if (!manager.isRequestPinShortcutSupported) return false
            val label = context.getString(R.string.private_browser_widget_title)
            val shortcut = ShortcutInfo.Builder(context, SHORTCUT_ID)
                .setShortLabel(label)
                .setIcon(Icon.createWithResource(context, R.drawable.ic_contour_browser_shortcut))
                .setIntent(entryIntent(context))
                .build()
            manager.requestPinShortcut(shortcut, null)
        }.getOrDefault(false)
    }
}
