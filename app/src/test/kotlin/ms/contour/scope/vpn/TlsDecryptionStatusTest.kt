package ms.contour.scope.vpn

import org.junit.Assert.*
import org.junit.Before
import org.junit.Test

class TlsDecryptionStatusTest {
    private val random = "ab".repeat(32)

    @Before fun clean() = TlsKeyIndex.reset()

    private fun fp(ech: Boolean = false, r: String = random) = TlsFingerprint("example.com", listOf("h2"), "TLS 1.3", 771, listOf(0x1301),
        emptyList(), emptyList(), emptyList(), "j", "r", ech, r)
    private fun hello(at: Long = 0, ech: Boolean = false, transport: String = "TCP/TLS", r: String = random) =
        TlsHandshake(at, "10.10.16.1", 50000, "1.2.3.4", 443, fp(ech, r), transport)

    @Test fun parsesNssKeyLogLines() {
        assertEquals(random, TlsKeyIndex.parseLine("CLIENT_HANDSHAKE_TRAFFIC_SECRET $random ${"cd".repeat(32)}"))
        assertEquals(random, TlsKeyIndex.parseLine("CLIENT_RANDOM ${random.uppercase()} ${"cd".repeat(48)}"))
        assertNull(TlsKeyIndex.parseLine("# comment"))
        assertNull(TlsKeyIndex.parseLine("CLIENT_RANDOM short ${"cd".repeat(48)}"))
        assertNull(TlsKeyIndex.parseLine("client_random $random secret"))
    }

    @Test fun incompleteLastLineWaitsForContinuation() {
        val line = "CLIENT_RANDOM $random ${"cd".repeat(48)}"
        TlsKeyIndex.feed(line.take(40))
        assertFalse(TlsKeyIndex.has(random))
        TlsKeyIndex.feed(line.drop(40) + "\n")
        assertTrue(TlsKeyIndex.has(random))
        assertEquals(1, TlsKeyIndex.sessions())
    }

    @Test fun statusFollowsKeysAndSettings() {
        val h = hello(at = 0)
        assertEquals(TlsDecryption.DECRYPTED, TlsDecryptionStatus.of(h, true, true, 100_000))
        assertEquals(TlsDecryption.OFF, TlsDecryptionStatus.of(h, false, false, 100_000))
        assertEquals(TlsDecryption.WAITING, TlsDecryptionStatus.of(h, false, true, 1_000))
        assertEquals(TlsDecryption.NO_KEY, TlsDecryptionStatus.of(h, false, true, 100_000))
        assertEquals(TlsDecryption.ECH_NO_KEY, TlsDecryptionStatus.of(hello(ech = true), false, true, 100_000))
        assertEquals(TlsDecryption.QUIC, TlsDecryptionStatus.of(hello(transport = "UDP/QUIC"), true, true, 100_000))
    }

    @Test fun adviceExplainsRecordingWithoutDecryption() {
        val lines = TlsDecryptionStatus.advice(listOf(TlsDecryption.OFF), mitmOn = false, recording = true, caInstalled = true, keyBytes = 0)
        assertEquals(1, lines.size)
        assertTrue(lines[0].contains("без расшифровки"))
    }

    @Test fun adviceStaysQuietWhenAllDecrypted() {
        val ok = List(5) { TlsDecryption.DECRYPTED }
        assertTrue(TlsDecryptionStatus.advice(ok, true, true, true, 4096).isEmpty())
    }

    @Test fun adviceWarnsAboutMissingKeysEchAndQuic() {
        val statuses = listOf(TlsDecryption.NO_KEY, TlsDecryption.NO_KEY, TlsDecryption.ECH_NO_KEY, TlsDecryption.QUIC)
        val lines = TlsDecryptionStatus.advice(statuses, mitmOn = true, recording = true, caInstalled = false, keyBytes = 0)
        assertTrue(lines.any { it.contains("не установлен") })
        assertTrue(lines.any { it.contains("Ключей пока нет") })
        assertTrue(lines.any { it.contains("ECH") })
        assertTrue(lines.any { it.contains("QUIC") })
    }
}
