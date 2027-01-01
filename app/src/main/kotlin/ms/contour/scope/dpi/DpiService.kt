package ms.contour.scope.dpi

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.os.IBinder
import ms.contour.scope.R

internal fun dpiNotification(context: Context, text: String, vpnTicket: Long = 0L): Notification {
    val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
    nm.createNotificationChannel(NotificationChannel("contour_dpi", "Локальный шлюз", NotificationManager.IMPORTANCE_LOW))
    val open = PendingIntent.getActivity(context, 0, ms.contour.scope.core.Screens.tool(context).putExtra("screen", "dpi"), PendingIntent.FLAG_IMMUTABLE)
    val stop = ms.contour.scope.vpn.session.VpnSessionManager.dpiStopPendingIntent(context, vpnTicket)
    return Notification.Builder(context, "contour_dpi").setSmallIcon(R.drawable.ic_contour_notification).setContentTitle("Локальный шлюз").setContentText(text)
        .setContentIntent(open).setOngoing(true).setOnlyAlertOnce(true).addAction(@Suppress("DEPRECATION") Notification.Action.Builder(0, "Остановить", stop).build()).build()
}

/** Режим «Прокси»: byedpi работает постоянно как SOCKS5 127.0.0.1:порт, VPN не занимается. */
class DpiService : Service() {
    @Volatile private var requested = false
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            DpiStore.setAutostart(this, false)
            requested = false
            DpiRuntime.stopIfOwner("service")
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
            return START_NOT_STICKY
        }
        if (intent == null && !DpiStore.autostart(this)) { stopSelf(startId); return START_NOT_STICKY }
        if (requested) return START_STICKY
        requested = true
        startForeground(NOTIFICATION_ID, dpiNotification(this, "Подготовка маршрута…"))
        val cfg = DpiStore.load(this).let { if (it.isVpn) it.copy(mode = "proxy") else it }
        Thread({
            if (requested && DpiRuntime.start(this, cfg, "service")) {
                if (!requested) { DpiRuntime.stopIfOwner("service"); return@Thread }
                val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
                var last = ""
                while (requested && DpiRuntime.ownedBy("service") && DpiRuntime.state.value.phase !in listOf(DpiPhase.ERROR, DpiPhase.STOPPED)) {
                    val detail = DpiRuntime.state.value.gatewayBrief()
                    if (detail != last && requested) { last = detail; nm.notify(NOTIFICATION_ID, dpiNotification(this, detail)) }
                    try { Thread.sleep(2000) } catch (_: InterruptedException) { break }
                }
                if (requested) { requested = false; stopForeground(STOP_FOREGROUND_REMOVE); stopSelf() }
            } else { requested = false; stopForeground(STOP_FOREGROUND_REMOVE); stopSelf() }
        }, "dpi-start").start()
        return START_STICKY
    }

    override fun onDestroy() { requested = false; DpiRuntime.stopIfOwner("service"); super.onDestroy() }

    companion object {
        const val ACTION_START = "ms.contour.scope.dpi.START"
        const val ACTION_STOP = "ms.contour.scope.dpi.STOP"
        const val NOTIFICATION_ID = 32050
    }
}
