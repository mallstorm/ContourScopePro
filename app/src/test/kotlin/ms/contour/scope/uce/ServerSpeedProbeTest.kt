package ms.contour.scope.uce

import java.io.ByteArrayInputStream
import java.io.InputStream
import java.net.SocketTimeoutException
import org.junit.Assert.*
import org.junit.Test

class ServerSpeedProbeTest {
    @Test fun readsAtMostTheBudgetAndReportsBitsPerSecond() {
        val stream = ByteArrayInputStream(ByteArray(2_048))
        val ticks = listOf(0L, 1_000_000_000L).iterator()
        val reading = readDownloadSample(stream, 1_000, now = ticks::next, wallTime = { 123L })
        assertEquals(1_000, reading.bytes)
        assertEquals(1_048, stream.available())
        assertTrue(reading.complete)
        assertEquals(123L, reading.measuredAt)
        assertEquals(1_000_000_000L, reading.nanos)
        assertEquals(0.008, reading.mbps!!, 0.000_001)
    }

    @Test fun marksSocketTimeoutAsPartialWhenEnoughBytesWereRead() {
        val stream = object : InputStream() {
            private var read = false
            override fun read(): Int = error("Unexpected single-byte read")
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                if (read) throw SocketTimeoutException()
                read = true
                return len
            }
        }
        val ticks = listOf(0L, 1_000_000_000L).iterator()
        val reading = readDownloadSample(stream, 16_384, now = ticks::next)
        assertFalse(reading.complete)
        assertEquals(8_192, reading.bytes)
        assertEquals(DownloadEnd.TIMEOUT, reading.end)
        assertEquals(0.065536, reading.mbps!!, 0.000_001)
    }

    @Test fun noSpeedFromTooFewBytesOrZeroDuration() {
        val ticks = listOf(0L, 1_000_000_000L).iterator()
        val reading = readDownloadSample(ByteArrayInputStream(ByteArray(100)), 8_192, now = ticks::next)
        assertFalse(reading.complete)
        assertEquals(DownloadEnd.EARLY_EOF, reading.end)
        assertNull(reading.mbps)
        assertNull(DownloadSample(1024, 0, DownloadEnd.COMPLETE, 123L).mbps)
    }

    @Test fun globalDeadlineBeforeBodyDoesNotReportSpeed() {
        val ticks = listOf(0L, 42L).iterator()
        val reading = readDownloadSample(ByteArrayInputStream(ByteArray(1_024)), 1_024,
            now = ticks::next, deadlineReached = { true }, wallTime = { 987L })
        assertEquals(DownloadEnd.TIMEOUT, reading.end)
        assertEquals(0, reading.bytes)
        assertNull(reading.mbps)
        assertEquals(987L, reading.measuredAt)
    }

    @Test fun refusesRedirectErrorPageWrongSizeAndConflictingFraming() {
        val headers = "Content-Type: application/octet-stream\r\nContent-Length: 1024\r\n"
        requireSpeedResponse("HTTP/1.1 200 OK\r\n$headers", 1024)
        listOf(
            "HTTP/1.1 302 Found\r\n$headers",
            "HTTP/1.1 200 OK\r\n" + headers.replace("application/octet-stream", "text/html"),
            "HTTP/1.1 200 OK\r\n" + headers.replace("1024", "100"),
            "HTTP/1.1 200 OK\r\n${headers}Transfer-Encoding: chunked\r\n",
            "HTTP/1.1 200 OK\r\n${headers}Content-Length: 1024\r\n",
            "HTTP/1.1 200 OK\r\n${headers}Content-Encoding: gzip\r\n"
        ).forEach { header -> assertTrue(runCatching { requireSpeedResponse(header, 1024) }.exceptionOrNull() is SpeedProbeError) }
    }
}
