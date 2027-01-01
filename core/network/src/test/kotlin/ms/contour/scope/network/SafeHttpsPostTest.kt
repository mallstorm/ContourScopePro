package ms.contour.scope.network

import org.junit.Assert.*
import org.junit.Test
import java.net.InetAddress
import javax.net.SocketFactory

class SafeHttpsPostTest {
    @Test fun rejectsPlaintextAndPrivateAddressBeforeConnecting() {
        val factory=SocketFactory.getDefault()
        assertTrue(runCatching { SafeHttpsPost.submit("http://public.test/",byteArrayOf(1),"fixture",{ error("must not resolve") },factory) }.isFailure)
        val e=runCatching { SafeHttpsPost.submit("https://public.test/",byteArrayOf(1),"fixture",{ arrayOf(InetAddress.getByName("127.0.0.1")) },factory) }.exceptionOrNull()
        assertTrue(e is AddressGuard.BlockedAddress)
    }
}
