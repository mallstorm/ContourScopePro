package ms.contour.scope.smartdns

import org.junit.Assert.*
import org.junit.Test

class DnsWireTest {
    private val domain = "example.com"
    private fun response(type: Int, code: Int = 0, answers: Int = 0): ByteArray =
        DnsWire.query(domain, type, 7).apply {
            this[2] = 0x81.toByte(); this[3] = (0x80 or code).toByte(); this[7] = answers.toByte()
        }
    private fun rr(type: Int, payload: ByteArray, owner: ByteArray = byteArrayOf(0xc0.toByte(), 12)) =
        owner + byteArrayOf(0, type.toByte(), 0, 1, 0, 0, 0, 10, 0, payload.size.toByte()) + payload

    @Test fun capturesAWithCompressedOwner() {
        val answer = response(1, answers = 1) + rr(1, byteArrayOf(93, 0, 0, 2))
        assertEquals("93.0.0.2", DnsWire.addresses(answer, domain, 1, 7).single().hostAddress)
    }

    @Test fun followsCnameWithoutTakingUnrelatedAddress() {
        val alias = byteArrayOf(1, 'b'.code.toByte(), 0)
        val answer = response(1, answers = 3) + rr(5, alias) + rr(1, byteArrayOf(94, 0, 0, 3), alias) +
            rr(1, byteArrayOf(95, 0, 0, 4), byteArrayOf(1, 'e'.code.toByte(), 0))
        assertEquals("94.0.0.3", DnsWire.addresses(answer, domain, 1, 7).single().hostAddress)
    }

    @Test fun capturesAAAA() {
        val addr = java.net.InetAddress.getByName("2606:4700::1111").address
        assertArrayEquals(addr, DnsWire.addresses(response(28, answers = 1) + rr(28, addr), domain, 28, 7).single().address)
    }

    @Test fun differentiatesNxDomainFromEmptyAnswer() {
        assertTrue(DnsWire.addresses(response(28), domain, 28, 7).isEmpty())
        val err = assertThrows(DnsResponseError::class.java) { DnsWire.addresses(response(28, 3), domain, 28, 7) }
        assertTrue(err.message!!.contains("NXDOMAIN"))
    }

    @Test fun refusesMismatchedAndTruncatedPackets() {
        assertThrows(DnsResponseError::class.java) { DnsWire.addresses(response(1), domain, 1, 0) }
        assertThrows(DnsResponseError::class.java) { DnsWire.addresses(response(1), "other.example", 1, 7) }
        assertThrows(DnsResponseError::class.java) { DnsWire.addresses(response(1, answers = 1), domain, 1, 7) }
    }

    @Test fun refusesCompressionCycle() {
        val head = response(1, answers = 1)
        val answer = head + rr(1, byteArrayOf(1, 1, 1, 1), byteArrayOf(0xc0.toByte(), head.size.toByte()))
        assertThrows(DnsResponseError::class.java) { DnsWire.addresses(answer, domain, 1, 7) }
    }
}
