package ms.contour.scope

import android.app.Activity
import android.app.Application
import android.app.NotificationChannel
import android.app.NotificationManager
import android.os.Build
import android.os.Bundle
import android.view.View
import android.view.WindowInsets
import androidx.activity.ComponentActivity

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        // Dedicated browser and router processes must not initialize the main app’s services.
        val process = Application.getProcessName()
        if (process.substringAfterLast(':') in setOf("i2pcore", "webbrowser", "torbrowser", "i2pbrowser", "dpivideo")) return
        ms.contour.scope.core.TaskCenter.initialize(this)
        ms.contour.scope.vpn.session.VpnSessionManager.staleRepair = { VpnStateRecovery.recoverIfStale(it) }
        ms.contour.scope.vpn.CrashLog.install(this)
        // Раздача по локальной сети удалена: сохранённые для неё устройства с паролями стираются.
        deleteSharedPreferences("vpn_share")
        registerActivityLifecycleCallbacks(LegacyInsets)
        ms.contour.scope.design.ThemePrefs.load(this)
        ms.contour.scope.design.UiPrefs.load(this)
        ms.contour.scope.uce.ToolRoutes.init(this) {
            val tor = ms.contour.scope.anon.AnonNet.state.value.tor
            val i2p = ms.contour.scope.anon.AnonNet.state.value.i2p
            ms.contour.scope.uce.UceEngine.get(this).routeContext().copy(
                torPort = if (tor.ready) tor.port else 0, i2pPort = if (i2p.ready) i2p.httpPort else 0)
        }
        val manager = getSystemService(NotificationManager::class.java)
        manager?.createNotificationChannel(NotificationChannel(CHANNEL_ALERTS, "Оповещения «Контур»", NotificationManager.IMPORTANCE_DEFAULT).apply {
            description = "Результаты проверок сайтов и каналов"
        })
        Thread({ ms.contour.scope.data.RestoredState.reload(this) }, "ContourScopeSchedules").start()
    }

    companion object { const val CHANNEL_ALERTS = "contour_alerts" }
}

/**
 * На Android 15+ окно рисуется под системными панелями. Прежние экраны (на обычных View) об этом не знают,
 * поэтому им автоматически добавляются отступы.
 */
private object LegacyInsets : Application.ActivityLifecycleCallbacks {
    override fun onActivityPostCreated(activity: Activity, savedInstanceState: Bundle?) {
        if (Build.VERSION.SDK_INT < 35 || activity is ComponentActivity) return
        val content = activity.findViewById<View>(android.R.id.content) ?: return
        content.setOnApplyWindowInsetsListener { view, insets ->
            val bars = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom)
            insets
        }
        content.requestApplyInsets()
    }
    override fun onActivityCreated(activity: Activity, savedInstanceState: Bundle?) {}
    override fun onActivityStarted(activity: Activity) {}
    override fun onActivityResumed(activity: Activity) {}
    override fun onActivityPaused(activity: Activity) {}
    override fun onActivityStopped(activity: Activity) {}
    override fun onActivitySaveInstanceState(activity: Activity, outState: Bundle) {}
    override fun onActivityDestroyed(activity: Activity) {}
}
