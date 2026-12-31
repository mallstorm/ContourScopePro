package ms.contour.scope.client

import org.junit.Assert.*
import org.junit.Test

class RdpProfileCodecTest {
    @Test fun fileIsCompatibleUnicodeAndPreservesExactNonstandardPortWithoutPassword() {
        val bytes=RdpProfileCodec.file("fd00::12",3390,"пользователь\npassword 51:b:wrong","DOMAIN",true,false,false)
        assertArrayEquals(byteArrayOf(0xff.toByte(),0xfe.toByte()),bytes.copyOfRange(0,2))
        val text=bytes.copyOfRange(2,bytes.size).toString(Charsets.UTF_16LE)
        val lines=text.split("\r\n")
        assertEquals("full address:s:[fd00::12]:3390",lines.first())
        assertTrue(lines.any{it.startsWith("username:s:DOMAIN\\пользователь")})
        assertFalse(lines.any{it.startsWith("password")})
        assertTrue("redirectclipboard:i:0" in lines)
        assertTrue("prompt for credentials:i:1" in lines)
        assertEquals(7,lines.count{it.isNotBlank()})
    }
}
