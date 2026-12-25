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
    if (nm.getNotificationChannel("contour_dpi") == null)
        nm.createNotificationChannel(NotificationChannel("contour_dpi", "Обход DPI", NotificationManager.IMPORTANCE_LOW))
    val open = PendingIntent.getActivity(context, 0, ms.contour.scope.core.Screens.tool(context).putExtra("screen", "dpi"), PendingIntent.FLAG_IMMUTABLE)
    val stopIntent = if (vpnTicket > 0) Intent(context, DpiVpnService::class.java).setAction(DpiService.ACTION_STOP)
        .putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, vpnTicket)
        else Intent(context, DpiService::class.java).setAction(DpiService.ACTION_STOP)
    val stop = PendingIntent.getService(context, if (vpnTicket > 0) 2 else 1, stopIntent, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
    return Notification.Builder(context, "contour_dpi").setSmallIcon(R.drawable.ic_launcher).setContentTitle("Обход DPI").setContentText(text)
        .setContentIntent(open).setOngoing(true).addAction(@Suppress("DEPRECATION") Notification.Action.Builder(0, "Остановить", stop).build()).build()
}

/** Режим «Прокси»: byedpi работает постоянно как SOCKS5 127.0.0.1:порт, VPN не занимается. */
class DpiService : Service() {
    @Volatile private var requested = false
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            requested = false
            DpiRuntime.stopIfOwner("service")
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
            return START_NOT_STICKY
        }
        if (requested) return START_STICKY
        requested = true
        startForeground(NOTIFICATION_ID, dpiNotification(this, "Запуск…"))
        val cfg = DpiStore.load(this).let { if (it.isVpn) it.copy(mode = "proxy") else it }
        Thread({
            if (requested && DpiRuntime.start(this, cfg, "service")) {
                if (!requested) { DpiRuntime.stopIfOwner("service"); return@Thread }
                val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
                nm.notify(NOTIFICATION_ID, dpiNotification(this, "SOCKS5 127.0.0.1:${DpiRuntime.port}"))
                while (requested && DpiRuntime.ownedBy("service") && DpiRuntime.state.value.phase !in listOf(DpiPhase.ERROR, DpiPhase.STOPPED)) {
                    try { Thread.sleep(1000) } catch (_: InterruptedException) { break }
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
