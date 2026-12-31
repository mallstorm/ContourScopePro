package ms.contour.scope.wifi

import android.app.Application
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class WifiRoomSamplesTest {
    @Test fun measurementsCannotMixAccessPointsOrStaleSignal() {
        val key=requireNotNull(WifiRoomSamples.fingerprint("ab:cd:ef:01:02:03"))
        val other=requireNotNull(WifiRoomSamples.fingerprint("ab:cd:ef:01:02:04"))
        val now=12000L
        val reads=listOf(-80,-53,-67,-61,-55).mapIndexed{i,v->WifiRoomSamples.Sample(key,v,now-5000+i*1200)}
        val m=requireNotNull(WifiRoomSamples.capture("Кухня",key,reads,now,1000))
        assertEquals(-61,m.median);assertEquals(-80,m.minimum);assertEquals(-53,m.maximum);assertEquals(5,m.count)
        assertEquals("Кухня",m.label);assertFalse(m.network.contains(":"))
        assertNull(WifiRoomSamples.capture("Кухня",other,reads,now,1000))
        assertNull(WifiRoomSamples.capture("Кухня",key,reads,now+5000,1000))
        assertNull(WifiRoomSamples.capture("Кухня",key,reads.take(2),now,1000))
        assertNull(WifiRoomSamples.capture("Кухня",key,reads+WifiRoomSamples.Sample(other,-45,now),now,1000))
        assertNull(WifiRoomSamples.fingerprint("02:00:00:00:00:00"))
    }

    @Test fun measurementCanBeReadFromActualPrivateLocalStore() {
        val app=RuntimeEnvironment.getApplication()
        val key=requireNotNull(WifiRoomSamples.fingerprint("ab:cd:ef:01:02:03"))
        val m=requireNotNull(WifiRoomSamples.capture("Коридор",key,listOf(
            WifiRoomSamples.Sample(key,-54,7000),WifiRoomSamples.Sample(key,-60,8000),
            WifiRoomSamples.Sample(key,-70,9000)),10000,1000))
        WifiRoomStore.add(app,m)
        assertEquals(m,WifiRoomStore.read(app).first())
        val raw=java.io.File(app.noBackupFilesDir,"wifi_room_measurements.json").readText()
        assertFalse(raw.contains("ab:cd:ef:01:02:03"));assertTrue(raw.contains("Коридор"))
    }
}
