package ms.contour.scope.uce

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import ms.contour.scope.R
import ms.contour.scope.vpn.session.VpnSessionManager

internal object AppRouteNotification {
    private const val CHANNEL = "contour.approutes"
    private const val NOTIFICATION = 4871

    fun show(service: android.app.Service, ticket: Long, text: String) {
        val manager = service.getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "Маршруты по приложениям", NotificationManager.IMPORTANCE_LOW))
        val stop = VpnSessionManager.appRoutesStopPendingIntent(service, ticket)
        service.startForeground(NOTIFICATION, Notification.Builder(service, CHANNEL).setSmallIcon(R.drawable.ic_contour_notification)
            .setContentTitle("«Контур» · маршруты по приложениям").setContentText(text).setOngoing(true)
            .addAction(Notification.Action.Builder(null, "Выключить", stop).build()).build())
    }
}
