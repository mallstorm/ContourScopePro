package ms.contour.scope.dpi

import android.content.Context
import java.io.File
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.ConcurrentLinkedDeque

/** Keep a reservation until its own engine stops. The OS socket is released
 * for the native listener to bind, but another worker cannot claim its port. */
internal class DpiPortPool(private val allocate: () -> Int) {
    private val held = mutableSetOf<Int>()
    @Synchronized fun free(): Int {
        repeat(128) { val p=allocate(); if (p !in held) return p }
        error("Нет свободного локального порта")
    }
    @Synchronized fun acquire(): Int = free().also { held.add(it) }
    @Synchronized fun release(port: Int) { held.remove(port) }
    @Synchronized fun reserved(port: Int) = port in held
}

/**
 * Один процесс ciadpi (byedpi) — локальный SOCKS5-сервер с обходом DPI. Отдельный процесс даёт изоляцию от сбоев
 * и позволяет подбирать стратегии параллельно на разных портах.
 */
class DpiEngine(private val context: Context) {
    @Volatile private var process: Process? = null
    private var isolatedPort: Int? = null
    @Volatile var port: Int = 0
        private set
    private val tail = ConcurrentLinkedDeque<String>()

    val logLines: List<String> get() = tail.toList()
    val isAlive: Boolean get() = process?.isAlive == true
    @Volatile var splitOrderError: Boolean = false
        private set
    @Volatile var traffic: GatewaySample? = null
        private set

    /** Запускает процесс и ждёт, пока порт начнёт принимать соединения. Возвращает null при успехе или текст ошибки. */
    @Synchronized fun start(args: List<String>, readyTimeoutMs: Int = 3000, telemetry: Boolean = false): String? {
        stop()
        val binary = binary(context) ?: return "Не найден исполняемый файл byedpi (libciadpi_exec.so). Поддерживается только arm64."
        val p = try {
            ProcessBuilder(listOf(binary.absolutePath) + args).directory(context.cacheDir).redirectErrorStream(true).apply {
                if (telemetry) environment()["CONTOUR_TRAFFIC"] = "1" else environment().remove("CONTOUR_TRAFFIC")
            }.start()
        } catch (e: Exception) {
            return "Не удалось запустить byedpi: ${e.message ?: e.javaClass.simpleName}"
        }
        process = p
        port = args.firstOrNull { it.startsWith("-p") }?.drop(2)?.toIntOrNull() ?: 1080
        tail.clear()
        splitOrderError = false
        traffic = null
        Thread({
            try { p.inputStream.bufferedReader().forEachLine { line ->
                if (line.startsWith("CONTOUR_TRAFFIC_V1 ")) {
                    if (telemetry && process === p) GatewaySample.parse(line, android.os.SystemClock.elapsedRealtime())?.let { sample ->
                        traffic = sample
                    }
                } else {
                    if (DpiStrategySafety.backwardsLog(line)) splitOrderError = true
                    tail.addLast(line); while (tail.size > 200) tail.pollFirst()
                }
            } } catch (_: Exception) { }
        }, "dpi-log").apply { isDaemon = true }.start()
        val deadline = android.os.SystemClock.elapsedRealtime() + readyTimeoutMs
        while (android.os.SystemClock.elapsedRealtime() < deadline) {
            if (!p.isAlive) return "byedpi завершился (код ${p.exitValue()}): " + tail.joinToString(" | ").take(300)
            try {
                Socket().use {
                    it.connect(InetSocketAddress("127.0.0.1", port), 250)
                    it.soTimeout = 250
                    it.getOutputStream().apply { write(byteArrayOf(5, 1, 0)); flush() }
                    val reply = java.io.DataInputStream(it.getInputStream())
                    if (reply.readUnsignedByte() == 5 && reply.readUnsignedByte() == 0 && p.isAlive) return null
                }
            } catch (_: Exception) { }
            try { Thread.sleep(60) } catch (_: InterruptedException) { stop(); Thread.currentThread().interrupt(); return "Запуск остановлен" }
        }
        stop()
        return "byedpi не открыл порт $port за ${readyTimeoutMs / 1000} с"
    }

    /** Dedicated temporary listener; reservations survive the whole probe.
     * No worker can accidentally test another strategy on its port. */
    @Synchronized fun startIsolated(extra: List<String>, readyTimeoutMs: Int = 2500): String? {
        stop()
        val leased = try { temporaryPorts.acquire() } catch (e: Exception) { return e.message ?: "Нет свободного порта" }
        var success = false
        try {
            val err = start(listOf("-i127.0.0.1","-p$leased") + extra, readyTimeoutMs)
            if (err == null) { isolatedPort = leased; success = true }
            return err
        } finally {
            if (!success) { try { stop() } finally { temporaryPorts.release(leased) } }
        }
    }

    @Synchronized fun stop() {
        val leased = isolatedPort
        isolatedPort = null
        val p = process
        process = null
        try {
            if (p != null) {
                try { p.destroy() } catch (_: Exception) { }
                try {
                    if (!p.waitFor(800, java.util.concurrent.TimeUnit.MILLISECONDS)) {
                        p.destroyForcibly()
                        p.waitFor(800, java.util.concurrent.TimeUnit.MILLISECONDS)
                    }
                } catch (_: Exception) { try { p.destroyForcibly() } catch (_: Exception) { } }
            }
        } finally { leased?.let(temporaryPorts::release) }
    }

    /** Ждёт завершения процесса (для надзора). */
    fun waitExit(): Int = try { process?.waitFor() ?: -1 } catch (_: InterruptedException) { -1 }

    companion object {
        fun binary(context: Context): File? {
            val f = File(context.applicationInfo.nativeLibraryDir, "libciadpi_exec.so")
            return if (f.exists() && (f.canExecute() || f.setExecutable(true))) f else null
        }

        fun available(context: Context) = binary(context) != null

        private val temporaryPorts = DpiPortPool {
            ServerSocket(0, 1, java.net.InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))).use { it.localPort }
        }
        /** Свободный локальный порт, исключая зарезервированные временные движки. */
        fun freePort(): Int = temporaryPorts.free()

        fun portFree(port: Int): Boolean = !temporaryPorts.reserved(port) && try {
            ServerSocket(port, 1, java.net.InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))).use { true }
        } catch (_: Exception) { false }
    }
}
