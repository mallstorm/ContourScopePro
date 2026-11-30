package pro.sitescope.app.uce

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.work.Constraints
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.NetworkType
import androidx.work.PeriodicWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import kotlinx.coroutines.CancellationException
import java.util.concurrent.TimeUnit

/** Foreground-service на время пользовательского сканирования и работы шлюза/ротации. */
class UceService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val engine = UceEngine.get(this)
        val notification = notification(engine)
        if (Build.VERSION.SDK_INT >= 34) startForeground(ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        else startForeground(ID, notification)
        if (intent?.action == ACTION_STOP) { engine.stopScan(); engine.disconnect() }
        // Пустой intent приходит, только когда система сама перезапустила службу.
        if (intent == null) { engine.restoreConnection(); return START_STICKY }
        if (!engine.scanning && !engine.connectionActive && intent?.getBooleanExtra(EXTRA_KEEP, false) != true) {
            stopForeground(STOP_FOREGROUND_REMOVE); stopSelf()
        }
        // Без разрешения пользователя служба не перезапускается и подключение не восстанавливается.
        val restore = engine.connectionActive && runCatching { engine.config.restoreConnection }.getOrDefault(false)
        return if (restore) START_STICKY else START_NOT_STICKY
    }

    private fun notification(engine: UceEngine): Notification {
        val manager = getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "Подключения и сканер", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, pro.sitescope.app.ui.ToolActivity::class.java).putExtra("screen", "keys"),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val stop = PendingIntent.getService(this, 1, Intent(this, UceService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE)
        val connection = engine.connections.state.value
        val scan = engine.scan.value
        val text = listOfNotNull(
            if (scan.running) "Проверено ${scan.checked}, рабочих ${scan.working}" else null,
            if (engine.connectionActive) "${connection.state.title}: ${connection.server?.endpoint.orEmpty()}" else null
        ).joinToString(" · ").ifEmpty { "Подготовка" }
        return Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.stat_sys_download_done)
            .setContentTitle("SiteScope · центр подключений").setContentText(text).setContentIntent(open).setOngoing(true).setOnlyAlertOnce(true)
            .addAction(Notification.Action.Builder(null, "Остановить", stop).build()).build()
    }

    companion object {
        @Volatile private var alive = false
        private const val CHANNEL = "uce"
        private const val ID = 7401
        private const val EXTRA_KEEP = "keep"
        private const val ACTION_STOP = "pro.sitescope.app.uce.STOP"

        fun sync(context: Context, keep: Boolean) {
            val engine = UceEngine.get(context)
            // Окончание одной операции не должно останавливать службу, пока идёт другая.
            val needed = keep || engine.scanning || engine.connectionActive
            if (!needed && !alive) return
            // Службу не гасим через stopService: до startForeground это аварийно завершает приложение,
            // поэтому она сама вызывает startForeground и затем останавливается.
            val intent = Intent(context, UceService::class.java).putExtra(EXTRA_KEEP, needed)
            runCatching { if (needed) context.startForegroundService(intent) else context.startService(intent) }
                .onSuccess { if (needed) alive = true }
                .onFailure { engine.log("Уведомление службы недоступно: ${it.javaClass.simpleName}") }
        }
    }

    override fun onDestroy() { alive = false; super.onDestroy() }
}

class UceRecheckWorker(context: Context, params: WorkerParameters) : CoroutineWorker(context, params) {
    override suspend fun doWork(): Result = try {
        val engine = UceEngine.get(applicationContext)
        engine.prepare(); engine.recheckDue(20)
        Result.success()
    } catch (e: CancellationException) { throw e
    } catch (e: Exception) { Result.success() }

    companion object {
        private const val NAME = "uce-recheck"
        /** WorkManager не запускает периодические задачи чаще раза в 15 минут; обходить это не пытаемся. */
        fun schedule(context: Context, enabled: Boolean) {
            val manager = WorkManager.getInstance(context)
            if (!enabled) { manager.cancelUniqueWork(NAME); return }
            val request = PeriodicWorkRequestBuilder<UceRecheckWorker>(30, TimeUnit.MINUTES)
                .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.UNMETERED).setRequiresBatteryNotLow(true).build()).build()
            manager.enqueueUniquePeriodicWork(NAME, ExistingPeriodicWorkPolicy.UPDATE, request)
        }
    }
}
