package ms.contour.scope.uce

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Intent
import ms.contour.scope.R
import ms.contour.scope.vpn.session.VpnContract

internal object AppRouteNotification {
    private const val CHANNEL = "contour.approutes"
    private const val NOTIFICATION = 4871

    fun show(service: AppRouteService, ticket: Long, text: String) {
        val manager = service.getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "Маршруты по приложениям", NotificationManager.IMPORTANCE_LOW))
        val stop = PendingIntent.getService(service, 1, Intent(service, AppRouteService::class.java)
            .setAction(AppRouteService.ACTION_STOP).putExtra(VpnContract.SESSION, ticket),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        service.startForeground(NOTIFICATION, Notification.Builder(service, CHANNEL).setSmallIcon(R.drawable.ic_contour_notification)
            .setContentTitle("«Контур» · маршруты по приложениям").setContentText(text).setOngoing(true)
            .addAction(Notification.Action.Builder(null, "Выключить", stop).build()).build())
    }
}
