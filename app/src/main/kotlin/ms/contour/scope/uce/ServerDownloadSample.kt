package ms.contour.scope.uce

import java.io.IOException
import java.io.InputStream
import java.net.SocketTimeoutException

internal const val SPEED_SAMPLE_BYTES = 2 * 1024 * 1024
private const val MIN_PARTIAL_BYTES = 8 * 1024

internal enum class DownloadEnd {
    COMPLETE, TIMEOUT, EARLY_EOF
}

internal data class DownloadSample(
    val bytes: Int,
    val nanos: Long,
    val end: DownloadEnd,
    val measuredAt: Long
) {
    val complete: Boolean get() = end == DownloadEnd.COMPLETE
    val mbps: Double? get() = if ((complete || bytes >= MIN_PARTIAL_BYTES) && bytes > 0 && nanos > 0)
        bytes * 8_000.0 / nanos else null
}

/** Counts only body bytes, after the caller has verified the transfer's HTTP framing and HTTPS. */
internal fun readDownloadSample(
    input: InputStream,
    limit: Int,
    now: () -> Long = System::nanoTime,
    deadlineReached: () -> Boolean = { false },
    wallTime: () -> Long = System::currentTimeMillis,
    ensureRoute: () -> Unit = {}
): DownloadSample {
    require(limit in 1..SPEED_SAMPLE_BYTES)
    val start = now()
    var count = 0
    var end = DownloadEnd.COMPLETE
    val buffer = ByteArray(8192)
    while (count < limit) {
        ensureRoute()
        if (deadlineReached()) {
            end = DownloadEnd.TIMEOUT
            break
        }
        val n = try {
            input.read(buffer, 0, minOf(buffer.size, limit - count))
        } catch (e: IOException) {
            if (e is SocketTimeoutException || deadlineReached()) {
                end = DownloadEnd.TIMEOUT
                break
            }
            throw e
        }
        if (n < 0) {
            end = if (deadlineReached()) DownloadEnd.TIMEOUT else DownloadEnd.EARLY_EOF
            break
        }
        count += n
    }
    ensureRoute() // Do not report a sample if another operation changed the measurement route.
    return DownloadSample(count, now() - start, end, wallTime())
}

internal class SpeedProbeError(message: String) : IOException(message)

/** Do not turn a redirect, proxy error page or compressed payload into a throughput reading. */
internal fun requireSpeedResponse(raw: String, expected: Int) {
    val lines = raw.split("\r\n")
    val code = lines.firstOrNull()?.split(' ')?.getOrNull(1)?.toIntOrNull()
    val headers = lines.drop(1).filter { ':' in it }.groupBy({ it.substringBefore(':').trim().lowercase(java.util.Locale.ROOT) }) {
        it.substringAfter(':').trim()
    }
    val bodyType = headers["content-type"]?.singleOrNull()?.substringBefore(';')?.trim()
    val length = headers["content-length"]?.singleOrNull()?.toIntOrNull()
    val encoding = headers["content-encoding"]
    if (code != 200 || bodyType?.equals("application/octet-stream", ignoreCase = true) != true ||
        length != expected || headers.containsKey("transfer-encoding") ||
        (encoding != null && encoding.singleOrNull()?.equals("identity", ignoreCase = true) != true)) {
        throw SpeedProbeError("Тестовый ресурс не вернул ожидаемый файл. Скорость не измерена")
    }
}
