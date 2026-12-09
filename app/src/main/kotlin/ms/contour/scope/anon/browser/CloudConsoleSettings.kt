package ms.contour.scope.anon.browser

import android.content.Context
import android.util.AtomicFile
import java.io.File
import java.io.RandomAccessFile
import java.nio.charset.StandardCharsets

/** Atomic, serialized reads and writes across the two named browser processes. No secrets stored. */
internal class CloudConsoleSettings(context: Context) {
    private val lock = File(context.noBackupFilesDir, "cloud-browser-origins.lock")
    private val file = AtomicFile(File(context.noBackupFilesDir, "cloud-browser-origins-v1"))

    fun read(): CloudConsoleEndpoints = locked {
        val bytes = try {
            file.openRead().use {
                val data = ByteArray(2048)
                var size = 0
                while (size < data.size) {
                    val n = it.read(data, size, data.size - size)
                    if (n <= 0) break
                    size += n
                }
                check(size < data.size && it.read() == -1)
                data.copyOf(size)
            }
        } catch (_: java.io.FileNotFoundException) {
            return@locked CloudConsoleEndpoints()
        }
        val lines = String(bytes, StandardCharsets.UTF_8).split('\n')
        check(lines.size == 2)
        fun origin(raw: String) = if (raw.isEmpty()) null else checkNotNull(CloudConsoleOrigin.parse(raw))
        CloudConsoleEndpoints(origin(lines[0]), origin(lines[1])).also { check(it.distinct()) }
    }

    fun write(endpoints: CloudConsoleEndpoints) = locked {
        require(endpoints.distinct())
        val payload = "${endpoints.tor?.url.orEmpty()}\n${endpoints.i2p?.url.orEmpty()}".toByteArray(StandardCharsets.UTF_8)
        require(payload.size < 2048)
        val output = file.startWrite()
        try {
            output.write(payload)
            file.finishWrite(output)
        } catch (e: Exception) {
            file.failWrite(output)
            throw e
        }
    }

    private fun <T> locked(action: () -> T): T = synchronized(localLock) {
        RandomAccessFile(lock, "rw").use { handle ->
            handle.channel.lock().use { action() }
        }
    }

    private companion object { val localLock = Any() }
}
