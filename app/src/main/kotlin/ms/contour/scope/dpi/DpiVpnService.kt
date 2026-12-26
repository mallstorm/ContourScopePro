package ms.contour.scope.dpi

import android.content.Context
import android.content.Intent
import android.net.VpnService
import android.os.ParcelFileDescriptor
import com.v2ray.ang.service.TProxyService

/** Режимы VPN: byedpi + tun2socks (HEV). Трафик выбранных приложений (или всех) идёт в TUN → SOCKS5 byedpi. */
class DpiVpnService : VpnService() {
    @Volatile private var tun: ParcelFileDescriptor? = null
    private var sessionTicket = 0L
    @Volatile private var cancelled = false
    private var shutdownDone = false
    private var bridge: TProxyService? = null
    @Volatile private var starting = false

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null) { stopSelf(); return START_NOT_STICKY }
        val ticket = ms.contour.scope.vpn.session.VpnSessionManager.ticket(intent)
        if (intent.action == DpiService.ACTION_STOP) {
            if (ticket == sessionTicket && ticket > 0) {
                DpiStore.setAutostart(this, false)
                cancelled = true; shutdown()
            }
            return START_NOT_STICKY
        }
        if (!ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.DPI_VPN, ticket)) { if (tun == null && !starting) stopSelf(startId); return START_NOT_STICKY }
        sessionTicket = ticket; cancelled = false; shutdownDone = false
        startForeground(DpiService.NOTIFICATION_ID, dpiNotification(this, "Подготовка маршрута…", sessionTicket))
        if (starting || tun != null) return START_NOT_STICKY
        starting = true
        failed = false
        failureReason = ""
        DpiRuntimeFail.set("")
        Thread({
            try { start() } catch (e: Throwable) {
                DpiRuntime.stopIfOwner("vpn")
                DpiRuntimeFail.set(e.message ?: e.javaClass.simpleName)
                fail(e.message ?: e.javaClass.simpleName)
                shutdown()
            } finally { starting = false }
        }, "dpi-vpn-start").start()
        return START_NOT_STICKY
    }

    @Synchronized private fun start() {
        val cfg = DpiStore.load(this)
        if (cfg.mode == "vpn_only" && cfg.apps.none { it != packageName }) throw IllegalStateException("Режим «только выбранные»: отметьте приложения на вкладке «Приложения»")
        if (!DpiRuntime.start(this, cfg, "vpn")) throw IllegalStateException(if (DpiRuntime.running) "Локальный DPI уже используется другим режимом" else DpiRuntime.state.value.message)
        val port = DpiRuntime.port
        val builder = Builder().setSession("«Контур» Обход DPI").setMtu(1500)
            .addAddress("10.10.14.1", 30).addRoute("0.0.0.0", 0).addDnsServer(cfg.dns.ifBlank { "1.1.1.1" })
        if (cfg.ipv6) builder.addAddress("fc00::10:10:14:1", 126).addRoute("::", 0).addDnsServer("2606:4700:4700::1111")
        if (android.os.Build.VERSION.SDK_INT >= 29) builder.setMetered(false)
        when (cfg.mode) {
            "vpn_only" -> {
                var added = 0
                cfg.apps.filter { it != packageName }.forEach { try { builder.addAllowedApplication(it); added++ } catch (_: android.content.pm.PackageManager.NameNotFoundException) { } }
                check(added > 0) { "Выбранные приложения не установлены. Выберите хотя бы одно установленное приложение." }
            }
            "vpn_except" -> { try { builder.addDisallowedApplication(packageName) } catch (_: Exception) { }; cfg.apps.forEach { try { builder.addDisallowedApplication(it) } catch (_: Exception) { } } }
            else -> try { builder.addDisallowedApplication(packageName) } catch (_: Exception) { }
        }
        check(!cancelled && ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnOwner.DPI_VPN, sessionTicket)) { "VPN-сеанс отменён" }
        val fd = builder.establish() ?: throw IllegalStateException("Android не создал VPN-интерфейс (нет разрешения?)")
        tun = fd
        val b = TProxyService(this, fd, port)
        b.startTun2Socks()
        bridge = b
        check(!cancelled && ms.contour.scope.vpn.session.VpnSessionManager.report(ms.contour.scope.vpn.session.VpnOwner.DPI_VPN, ms.contour.scope.vpn.session.VpnPhase.ACTIVE, "", sessionTicket)) { "VPN-сеанс отменён" }
        // Если движок окончательно упал, VPN нельзя оставлять включённым: весь трафик ушёл бы в «пустоту». Выключаем VPN и сообщаем причину.
        Thread({
            val ticket = sessionTicket
            var notReadySince = 0L
            while (tun != null && sessionTicket == ticket) {
                try { Thread.sleep(2000) } catch (_: InterruptedException) { break }
                val st = DpiRuntime.state.value
                val now = android.os.SystemClock.elapsedRealtime()
                if (st.phase != DpiPhase.RUNNING) { if (notReadySince == 0L) notReadySince = now } else notReadySince = 0L
                if (tun != null && sessionTicket == ticket && (st.phase == DpiPhase.ERROR || st.phase == DpiPhase.STOPPED || !DpiRuntime.ownedBy("vpn") || (notReadySince > 0 && now - notReadySince > 15000))) {
                    DpiRuntimeFail.set("Обход остановился: " + st.message)
                    fail("Обход остановился: " + st.message)
                    shutdown()
                    break
                }
            }
        }, "dpi-vpn-watch").apply { isDaemon = true }.start()
        getSystemService(Context.NOTIFICATION_SERVICE).let { (it as android.app.NotificationManager).notify(DpiService.NOTIFICATION_ID, dpiNotification(this, "Маршрут активен · " + modeTitle(cfg), sessionTicket)) }
    }

    private fun modeTitle(cfg: DpiConfig) = when (cfg.mode) {
        "vpn_only" -> "${cfg.apps.size} прил."
        "vpn_except" -> "все, кроме ${cfg.apps.size}"
        else -> "все приложения"
    }

    @Volatile private var failed = false
    private var failureReason = ""

    private fun fail(reason: String) {
        failed = true
        failureReason = reason
    }

    @Synchronized private fun shutdown() {
        if (shutdownDone) return
        shutdownDone = true; cancelled = true
        try { bridge?.stopTun2Socks() } catch (_: Throwable) { }
        bridge = null
        try { tun?.close() } catch (_: Exception) { }
        tun = null
        DpiRuntime.stopIfOwner("vpn")
        // После сбоя причина остаётся в состоянии до нового запуска.
        ms.contour.scope.vpn.session.VpnSessionManager.report(ms.contour.scope.vpn.session.VpnOwner.DPI_VPN, if (failed) ms.contour.scope.vpn.session.VpnPhase.ERROR else ms.contour.scope.vpn.session.VpnPhase.IDLE, failureReason, sessionTicket)
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
    }

    override fun onRevoke() {
        if (ms.contour.scope.vpn.session.VpnSessionManager.owns(ms.contour.scope.vpn.session.VpnOwner.DPI_VPN, sessionTicket))
            DpiStore.setAutostart(this, false)
        cancelled = true; shutdown()
    }
    override fun onDestroy() { cancelled = true; shutdown(); super.onDestroy() }
}

/** Последняя причина сбоя запуска VPN — для показа на экране. */
object DpiRuntimeFail {
    @Volatile var last: String = ""
    fun set(text: String) { last = text }
}
