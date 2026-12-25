package ms.contour.scope.smartdns

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import ms.contour.scope.diagnostics.BlockingProbe
import org.json.JSONArray
import org.json.JSONObject
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.util.concurrent.TimeUnit
import kotlin.random.Random

/**
 * Diagnostic-only DoQ using the bundled native sing-box CLI. A single temporary
 * DNS-only TCP loopback listener per comparison row; no Android VPN or fallback
 * resolver. The upstream QUIC server is pinned to a public bootstrap IP and TLS
 * verifies the documented server name. Refuse an unverified native network path.
 */
internal class DoqDiagnostic private constructor(private val process: Process, private val config: File,
    private val port: Int, private val unchanged: () -> Boolean) : java.io.Closeable {
    fun lookup(host: String, type: Int): List<InetAddress> {
        if (!unchanged() || !process.isAlive) throw DnsResponseError("Прямой маршрут DoQ недоступен")
        val id = Random.nextInt(65536)
        val query = DnsWire.query(host, type, id)
        return Socket().use { socket ->
            socket.connect(InetSocketAddress("127.0.0.1", port), 1500)
            socket.soTimeout = 4000
            DataOutputStream(socket.outputStream).apply { writeShort(query.size); write(query); flush() }
            val input = DataInputStream(socket.inputStream)
            val bytes = ByteArray(input.readUnsignedShort()).also { input.readFully(it) }
            if (!unchanged() || !process.isAlive) throw DnsResponseError("Сеть DoQ изменилась")
            DnsWire.addresses(bytes, host, type, id)
        }
    }

    override fun close() {
        runCatching { process.destroyForcibly(); process.waitFor(1, TimeUnit.SECONDS) }
        config.delete()
    }

    companion object {
        fun config(host: String, address: InetAddress, port: Int): JSONObject {
            require(BlockingProbe.isPublic(address) && port in 1024..65535)
            require(host in setOf("dns.dns-ai.ru", "dns.magicdns.ru", "api.magicinfo.art"))
            val server = JSONObject().put("type", "quic").put("tag", "doq")
                .put("server", address.hostAddress).put("server_port", 853)
                .put("tls", JSONObject().put("enabled", true).put("server_name", host).put("insecure", false))
            val dns = JSONObject().put("servers", JSONArray().put(server)).put("final", "doq").put("disable_cache", true)
            val inbound = JSONObject().put("type", "direct").put("tag", "dns-loop")
                .put("listen", "127.0.0.1").put("listen_port", port).put("network", "tcp")
                .put("override_address", "127.0.0.1").put("override_port", 53)
            val rules = JSONArray().put(JSONObject().put("inbound", JSONArray().put("dns-loop")).put("action","hijack-dns"))
                .put(JSONObject().put("action", "reject"))
            return JSONObject().put("log", JSONObject().put("disabled", true))
                .put("dns", dns).put("inbounds", JSONArray().put(inbound))
                .put("outbounds", JSONArray().put(JSONObject().put("type", "direct").put("tag", "direct")))
                .put("route", JSONObject().put("rules", rules).put("final", "direct"))
        }

        fun open(context: Context, network: Network, host: String): DoqDiagnostic {
            val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            fun unchanged() = cm.activeNetwork == network && cm.getNetworkCapabilities(network)?.let {
                !it.hasTransport(NetworkCapabilities.TRANSPORT_VPN) && it.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
            } == true
            if (!unchanged()) throw DnsResponseError("Для DoQ нужна активная прямая сеть без VPN")
            val exe = File(context.applicationInfo.nativeLibraryDir, "libsingbox_exec.so")
            if (!exe.isFile || !exe.canExecute()) throw DnsResponseError("В APK нет исполняемого sing-box для DoQ")
            val ip = network.getAllByName(host).firstOrNull(BlockingProbe::isPublic)
                ?: throw DnsResponseError("Нет публичного IP DoQ")
            val port = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }
            val file = File.createTempFile("contour-doq-", ".json", context.cacheDir)
            var child: Process? = null
            try {
                file.writeText(config(host, ip, port).toString())
                val started = ProcessBuilder(exe.absolutePath, "run", "-c", file.absolutePath)
                    .redirectErrorStream(true).redirectOutput(File("/dev/null")).start()
                child = started
                val deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(4)
                while (System.nanoTime() < deadline) {
                    if (!unchanged() || !started.isAlive) throw DnsResponseError("DoQ: sing-box не запустился или сеть изменилась")
                    if (Thread.currentThread().isInterrupted) throw InterruptedException()
                    val ready = runCatching { Socket().use { it.connect(InetSocketAddress("127.0.0.1", port), 180) } }.isSuccess
                    if (ready) return DoqDiagnostic(started, file, port, ::unchanged)
                    Thread.sleep(100)
                }
                throw DnsResponseError("DoQ: локальный DNS не запустился вовремя")
            } catch (e: Throwable) {
                runCatching { child?.destroyForcibly(); child?.waitFor(1, TimeUnit.SECONDS) }
                file.delete()
                throw e
            }
        }
    }
}
