package ms.contour.scope.smartdns

import java.net.InetAddress
import java.net.SocketTimeoutException
import java.util.concurrent.CancellationException
import javax.net.ssl.SSLHandshakeException
import org.junit.Assert.*
import org.junit.Test

class SmartDnsPreflightTest {
    @Test fun queriesOnceAndAcceptsPublicAddress() {
        var calls = 0
        val result = SmartDnsPreflight.check { calls++; listOf(InetAddress.getByAddress(byteArrayOf(93, 1, 2, 3))) }
        assertEquals(1, calls)
        assertTrue(result.ok)
    }

    @Test fun rejectsEmptyAndNonPublicAnswers() {
        assertFalse(SmartDnsPreflight.check { emptyList() }.ok)
        val local = SmartDnsPreflight.check { listOf(InetAddress.getByAddress(byteArrayOf(10, 0, 0, 1))) }
        assertFalse(local.ok)
        assertTrue(local.detail.contains("непубличные"))
    }

    @Test fun distinguishesTimeoutTlsAndHttpResponses() {
        assertTrue(SmartDnsPreflight.check { throw SocketTimeoutException() }.detail.contains("не ответил вовремя"))
        assertTrue(SmartDnsPreflight.check { throw SSLHandshakeException("internal") }.detail.contains("TLS"))
        assertTrue(SmartDnsPreflight.check { throw SmartDnsHttpError("HTTP 505") }.detail.contains("505"))
    }

    @Test(expected = CancellationException::class)
    fun propagatesCancellation() { SmartDnsPreflight.check { throw CancellationException() } }
}
