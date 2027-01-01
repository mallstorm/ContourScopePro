package ms.contour.scope.uce

import android.content.pm.PackageManager
import android.net.VpnService
import android.os.ParcelFileDescriptor
import ms.contour.scope.vpn.session.VpnOrigin
import ms.contour.scope.vpn.session.VpnOwner
import ms.contour.scope.vpn.session.VpnSessionManager
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong

/** Coordinates automatic startup, including late physical-network availability and cancellation. */
internal class AppRouteRestore(
    private val service: VpnService,
    private val executor: ScheduledThreadPoolExecutor,
    private val ticket: () -> Long,
    private val tunnel: () -> Boolean,
    private val snapshot: () -> NetworkStatus,
    private val awaitReady: (() -> Unit) -> Unit,
    private val apply: () -> Unit,
    private val guarded: (Long?, Int, () -> Unit) -> Unit,
    private val onWaiting: (String, Long) -> Unit,
    private val finish: (String) -> Unit
) {
    data class NetworkStatus(val physicalReady: Boolean, val vpnPresent: Boolean)
    private val generation = AtomicLong()
    fun newRequest(): Long = generation.incrementAndGet()
    fun cancel() { generation.incrementAndGet() }
    fun current(sequence: Long): Boolean =
        sequence == generation.get() && !executor.isShutdown && AppRouteAutostart.wanted(service) &&
            VpnSessionManager.acceptsStart(VpnOwner.APP_ROUTES, ticket())

    fun restartKilled(startId: Int): Int {
        // Android may recreate the foreground service after reclaiming its process.
        val restored = AppRouteAutostart.shouldResume(AppRouteAutostart.wanted(service), VpnSessionManager.consentIntent(service) == null) &&
            !VpnSessionManager.slot.phase.occupies && runCatching {
                VpnSessionManager.startAppRoutes(service, VpnOrigin.AUTOMATIC)
            }.getOrDefault(false)
        if (!restored) service.stopSelf(startId)
        return if (restored) android.app.Service.START_STICKY else android.app.Service.START_NOT_STICKY
    }

    fun run(sequence: Long, failures: Int) {
        if (!current(sequence)) return
        if (VpnSessionManager.consentIntent(service) != null) {
            AppRouteAutostart.set(service, false)
            finish("Разрешение VPN отозвано")
            return
        }
        guarded(sequence, failures, action@{
            if (!tunnel()) {
                val network = snapshot()
                if (!network.physicalReady || network.vpnPresent) {
                    val reason = if (network.vpnPresent) "Ожидание освобождения VPN" else "Ожидание Wi-Fi или мобильной сети"
                    waitForRetry(sequence, failures, reason, false)
                    return@action
                }
                awaitReady {
                    if (!current(sequence)) throw InterruptedException("Запуск отменён")
                }
            }
            if (current(sequence)) apply()
        })
    }

    fun waitForRetry(sequence: Long, failures: Int, reason: String, networkReady: Boolean): Boolean {
        val delay = AppRouteAutostart.retryDelaySeconds(AppRouteAutostart.wanted(service),
            VpnSessionManager.consentIntent(service) == null, current(sequence), networkReady, failures) ?: return false
        onWaiting(reason, delay)
        executor.schedule({ run(sequence, if (networkReady) failures + 1 else failures) }, delay, TimeUnit.SECONDS)
        return true
    }

    companion object {
        fun worker() = ScheduledThreadPoolExecutor(1).apply {
            setExecuteExistingDelayedTasksAfterShutdownPolicy(false)
            removeOnCancelPolicy = true
        }

        /** Never replace another Android VPN without an explicit user stop. */
        fun awaitFreeVpn(cancel: () -> Unit = {}, vpnPresent: () -> Boolean) {
            val deadline = android.os.SystemClock.elapsedRealtime() + 4000
            while (vpnPresent() && android.os.SystemClock.elapsedRealtime() < deadline) { cancel(); Thread.sleep(100) }
            cancel()
            check(!vpnPresent()) { "Сначала выключите другой VPN (в том числе VPN «Контур» и защиту от утечки)" }
        }

        fun establish(service: VpnService, apps: Set<String>): ParcelFileDescriptor {
            val builder = service.Builder().setSession("«Контур» · приложения").setMtu(AppRouteConfig.MTU)
                .addAddress("10.10.16.1", 30).addRoute("0.0.0.0", 0).addDnsServer(AppRouteConfig.VPN_DNS)
                .addAddress("fc00::10:10:16:1", 126).addRoute("::", 0)
            // Only selected installed applications enter this tunnel.
            apps.forEach { pkg ->
                try { builder.addAllowedApplication(pkg) }
                catch (e: PackageManager.NameNotFoundException) { error("Приложение $pkg удалено. Нажмите «Применить» ещё раз") }
            }
            return builder.establish() ?: error("Android не создал VPN. Разрешите VPN и повторите")
        }
    }
}
