package ms.contour.scope

import org.junit.Assert.*
import org.junit.Test
import java.net.ServerSocket
import java.net.InetAddress
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

class XrayProfilePreflightTest {
    @Test(timeout=10000) fun malformedEndpointNeverPoisonsRealLoopbackProbe() {
        XrayProfilePreflight.cancel()
        assertThrows(IllegalArgumentException::class.java) { XrayProfilePreflight.check("not-an-endpoint") }
        assertFalse(XrayProfilePreflight.isRunning())
        ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { listener ->
            listener.soTimeout=2000
            val result=XrayProfilePreflight.check("127.0.0.1:${listener.localPort}")
            listener.accept().use { }
            assertEquals(listener.localPort,result.port);assertTrue(result.delayMs>=0)
            assertFalse(XrayProfilePreflight.isRunning())
        }
    }

    @Test(timeout=10000) fun cancelledAttemptCannotClearOrCancelNewAttempt() {
        XrayProfilePreflight.cancel()
        val pool=Executors.newFixedThreadPool(2)
        val firstEntered=CountDownLatch(1);val secondEntered=CountDownLatch(1)
        val releaseFirst=CountDownLatch(1);val releaseSecond=CountDownLatch(1)
        try {
            val first=pool.submit<Boolean>{
                try {
                    XrayProfilePreflight.checkFixture("127.0.0.1:1234") {
                        firstEntered.countDown()
                        while(releaseFirst.count>0)try{releaseFirst.await()}catch(_:InterruptedException){}
                        XrayProfilePreflight.Result("old",1234,0)
                    }
                    false
                } catch(_:InterruptedException){true}
            }
            assertTrue(firstEntered.await(2,TimeUnit.SECONDS))
            XrayProfilePreflight.cancel()
            val second=pool.submit<XrayProfilePreflight.Result>{
                XrayProfilePreflight.checkFixture("127.0.0.1:1235") {
                    secondEntered.countDown();releaseSecond.await()
                    XrayProfilePreflight.Result("new",1235,0)
                }
            }
            assertTrue(secondEntered.await(2,TimeUnit.SECONDS))
            releaseFirst.countDown()
            assertTrue(first.get(2,TimeUnit.SECONDS))
            assertTrue(XrayProfilePreflight.isRunning())
            assertThrows(IllegalStateException::class.java) { XrayProfilePreflight.check("127.0.0.1:1236") }
            releaseSecond.countDown()
            assertEquals("new",second.get(2,TimeUnit.SECONDS).host)
            assertFalse(XrayProfilePreflight.isRunning())
        } finally {
            releaseFirst.countDown();releaseSecond.countDown();XrayProfilePreflight.cancel();pool.shutdownNow()
        }
    }
}
