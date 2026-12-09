package ms.contour.scope.uce

import android.app.Application
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class ServerSpeedHistoryTest {
    @Test fun keepsThreeMostRecentSamplesPerServerAndSeparatesServers() {
        val app = RuntimeEnvironment.getApplication()
        for (i in 1L..4L) {
            ServerSpeedHistory.record(app, 101, DownloadSample(2_000, 1_000_000, DownloadEnd.TIMEOUT, i))
        }
        val completed = DownloadSample(SPEED_SAMPLE_BYTES, 2_500_000L, DownloadEnd.COMPLETE, 5L)
        ServerSpeedHistory.record(app, 102, completed)
        assertEquals(listOf(4L, 3L, 2L), ServerSpeedHistory.latest(app, 101).map { it.measuredAt })
        assertEquals(listOf(completed), ServerSpeedHistory.latest(app, 102))
        assertTrue(ServerSpeedHistory.latest(app, 103).isEmpty())
    }

    @Test fun evictsOldestSamplesAcrossAllServersAtTheSharedLimit() {
        val app = RuntimeEnvironment.getApplication()
        val sample = DownloadSample(0, 1_000_000, DownloadEnd.EARLY_EOF, 123L)
        for (i in 1L..91L) ServerSpeedHistory.record(app, i, sample)
        assertTrue(ServerSpeedHistory.latest(app, 1).isEmpty())
        assertEquals(listOf(sample), ServerSpeedHistory.latest(app, 2))
        assertEquals(listOf(sample), ServerSpeedHistory.latest(app, 91))
    }
}
