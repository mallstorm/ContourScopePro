package ms.contour.scope.anon.browser

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.net.Uri
import android.os.Binder
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import ms.contour.scope.anon.AnonNet
import ms.contour.scope.anon.RunPhase

/** Owns per-mode loopback gateways in the main process, where the existing engines report readiness. */
class LocalBrowserGatewayProvider : ContentProvider() {
    private val lock = Any()
    private val main = Handler(Looper.getMainLooper())
    private val gateways = mutableMapOf<LocalBrowserMode, LocalBrowserGateway>()
    private val expire = mutableMapOf<LocalBrowserMode, Runnable>()

    override fun onCreate() = true

    override fun call(method: String, arg: String?, extras: Bundle?): Bundle {
        if (Binder.getCallingUid() != Process.myUid()) throw SecurityException("Private browser route")
        if (method != "route") throw IllegalArgumentException("Invalid route method")
        val mode = LocalBrowserMode.entries.firstOrNull { it.id == arg }
            ?: throw IllegalArgumentException("Unknown browser mode")
        val app = checkNotNull(context).applicationContext
        AnonNet.init(app)
        val state = AnonNet.state.value

        if (extras?.getBoolean("start") == true && mode != LocalBrowserMode.WEB) {
            main.post {
                when (mode) {
                    LocalBrowserMode.TOR -> if (AnonNet.state.value.tor.phase in listOf(RunPhase.OFF, RunPhase.FAILED)) AnonNet.startTor()
                    LocalBrowserMode.I2P -> if (AnonNet.state.value.i2p.phase in listOf(RunPhase.OFF, RunPhase.FAILED)) AnonNet.startI2p()
                    LocalBrowserMode.WEB -> Unit
                }
            }
        }

        val engineReady = when (mode) {
            LocalBrowserMode.TOR -> state.tor.ready
            LocalBrowserMode.I2P -> state.i2p.ready
            LocalBrowserMode.WEB -> true
        }
        val port = synchronized(lock) {
            val existing = gateways[mode]
            if (!engineReady) {
                existing?.close()
                gateways.remove(mode)
                expire.remove(mode)?.let(main::removeCallbacks)
                0
            } else {
                val gateway = existing ?: runCatching {
                    LocalBrowserGateway(mode, upstreamPort = {
                        // Read an atomic snapshot for each request. Losing the network never enables direct mode.
                        val latest = AnonNet.state.value
                        when (mode) {
                            LocalBrowserMode.TOR -> if (latest.tor.ready) latest.tor.port else 0
                            LocalBrowserMode.I2P -> if (latest.i2p.ready) latest.i2p.httpPort else 0
                            LocalBrowserMode.WEB -> 0
                        }
                    })
                }.getOrNull()?.also { gateways[mode] = it }

                if (gateway == null) 0 else {
                    expire.remove(mode)?.let(main::removeCallbacks)
                    // Don't keep an unused TCP listener on localhost indefinitely.
                    val deadline = object : Runnable {
                        override fun run() {
                            synchronized(lock) {
                                if (expire[mode] !== this) return
                                gateways.remove(mode)?.close()
                                expire.remove(mode)
                            }
                        }
                    }
                    expire[mode] = deadline
                    main.postDelayed(deadline, 60_000L)
                    gateway.port
                }
            }
        }
        val status = when {
            engineReady && port == 0 -> "Не удалось открыть локальный маршрут"
            mode == LocalBrowserMode.TOR -> state.tor.message
            mode == LocalBrowserMode.I2P -> state.i2p.message
            else -> "Обычный интернет · системная сеть Android"
        }
        return Bundle().apply {
            putInt("port", port)
            putBoolean("ready", engineReady && port != 0)
            putString("status", status)
        }
    }

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor? = null
    override fun getType(uri: Uri): String? = null
    override fun insert(uri: Uri, values: ContentValues?): Uri? = null
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0
    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?): Int = 0
}
