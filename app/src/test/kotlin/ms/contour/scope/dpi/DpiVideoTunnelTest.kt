package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test
import java.io.DataInputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

class DpiVideoTunnelTest {
    @Test fun onlyNamedHttpsCdnThroughChosenSocksCountsBytesNoExternalNetwork() {
        val loop=InetAddress.getByName("127.0.0.1")
        val payload=ByteArray(180_000){ (it%251).toByte() }
        ServerSocket(0,1,loop).use { fake ->
            val pool=Executors.newSingleThreadExecutor()
            try {
                val task=pool.submit<String> {
                    fake.accept().use { s ->
                        val i=DataInputStream(s.getInputStream());val out=s.getOutputStream()
                        assertArrayEquals(byteArrayOf(5,1,0),ByteArray(3).also { i.readFully(it) })
                        out.write(byteArrayOf(5,0));out.flush()
                        assertArrayEquals(byteArrayOf(5,1,0,3),ByteArray(4).also { i.readFully(it) })
                        val name=ByteArray(i.readUnsignedByte()).also { i.readFully(it) }.toString(Charsets.US_ASCII)
                        assertEquals(443,i.readUnsignedShort())
                        out.write(byteArrayOf(5,0,0,1,127,0,0,1,0,0));out.flush()
                        out.write(payload);out.flush()
                        name
                    }
                }
                DpiVideoTunnel(fake.localPort){true}.use { gateway ->
                    Socket(loop,gateway.port).use { client ->
                        client.soTimeout=5000
                        client.getOutputStream().write("CONNECT rr1---sn-fixture.googlevideo.com:443 HTTP/1.1\r\nHost: rr1---sn-fixture.googlevideo.com:443\r\n\r\n".toByteArray())
                        val input=DataInputStream(client.getInputStream())
                        val expected="HTTP/1.1 200 Connection Established\r\n\r\n".toByteArray()
                        assertArrayEquals(expected,ByteArray(expected.size).also { input.readFully(it) })
                        assertArrayEquals(payload,ByteArray(payload.size).also { input.readFully(it) })
                    }
                    assertEquals("rr1---sn-fixture.googlevideo.com",task.get(5,TimeUnit.SECONDS))
                    repeat(20) { if(gateway.mediaBytes<payload.size)Thread.sleep(10) }
                    assertEquals(payload.size.toLong(),gateway.mediaBytes)
                    assertEquals(payload.size.toLong(),gateway.bytes)
                }
            } finally { pool.shutdownNow() }
        }
    }

    @Test fun rejectsPlaintextWrongPortPrivateAndLookalikeBeforeSocks() {
        fun parse(s:String)=DpiVideoTunnel.readConnect((s+"\r\n\r\n").byteInputStream())
        assertNull(parse("GET https://www.youtube.com/ HTTP/1.1"))
        assertNull(parse("CONNECT www.youtube.com:80 HTTP/1.1"))
        assertNull(parse("CONNECT 127.0.0.1:443 HTTP/1.1"))
        assertNull(parse("CONNECT googlevideo.com.evil:443 HTTP/1.1"))
        assertEquals("www.youtube.com",parse("CONNECT www.youtube.com:443 HTTP/1.1"))
    }
}
