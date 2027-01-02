package ms.contour.scope.dpi

import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

class DpiConcurrencyTest {
    @Test fun sevenWorkersActuallyOverlapOnSevenDistinctLoopbackListeners() = runBlocking {
        val loopback = InetAddress.getByName("127.0.0.1")
        val ports = DpiPortPool { ServerSocket(0,1,loopback).use { it.localPort } }
        val activePorts = ConcurrentHashMap.newKeySet<Int>()
        val firstWave = CountDownLatch(7)
        val active = AtomicInteger()
        val maximum = AtomicInteger()
        val done = AtomicInteger()
        DpiSearchConcurrency.forEach((1..14).toList(),7) {
            val port=ports.acquire()
            try {
                ServerSocket(port,1,loopback).use {
                    assertTrue(activePorts.add(port))
                    val count=active.incrementAndGet()
                    maximum.updateAndGet { old -> maxOf(old,count) }
                    firstWave.countDown()
                    assertTrue("All seven strategies must run concurrently",firstWave.await(5,TimeUnit.SECONDS))
                    active.decrementAndGet()
                    activePorts.remove(port)
                    done.incrementAndGet()
                }
            } finally { ports.release(port) }
        }
        assertEquals(7,maximum.get())
        assertEquals(14,done.get())
        assertTrue(activePorts.isEmpty())
    }

    @Test fun releasedEphemeralPortDoesNotGetReusedByAnotherActiveWorker() {
        val sequence = ArrayDeque(listOf(16000,16000,16001,16000))
        val ports=DpiPortPool { sequence.removeFirst() }
        val first=ports.acquire()
        val second=ports.acquire()
        assertEquals(16000,first)
        assertEquals(16001,second)
        assertTrue(ports.reserved(first))
        ports.release(first)
        assertFalse(ports.reserved(first))
        assertEquals(16000,ports.acquire())
    }

    @Test fun limitIsSevenOnBothNetworksWithBoundedSocketFanout() {
        assertEquals(1,DpiSearchConcurrency.workers(0))
        assertEquals(7,DpiSearchConcurrency.workers(99))
        for (workers in 1..7) {
            assertTrue(workers * DpiSearchConcurrency.probesPerWorker(workers,false) <= 14)
            assertTrue(workers * DpiSearchConcurrency.probesPerWorker(workers,true) <= 7)
        }
        assertEquals(7,DpiSearchConcurrency.workers(7))
        assertEquals(2,DpiSearchConcurrency.probesPerWorker(7,false))
        assertEquals(1,DpiSearchConcurrency.probesPerWorker(7,true))
    }
}
