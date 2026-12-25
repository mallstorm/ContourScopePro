package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class QuicEvidenceCacheTest {
    @Test fun proofExpiresAndNetworkOrCoreChangeClears() {
        val c = QuicEvidenceCache()
        val core = Any()
        c.resetFor(core, "wifi")
        assertEquals("one", c.due(listOf("one", "two"), 1))
        c.record(core, "wifi", "one", 10, 20)
        assertTrue(c.valid("one", 11))
        assertFalse(c.valid("two", 11))
        assertEquals("two", c.due(listOf("one", "two"), 11))
        assertFalse(c.valid("one", 300010))
        c.resetFor(core, "mobile")
        c.record(core, "wifi", "one", 20, 20)
        assertFalse(c.valid("one", 21))
        c.record(core, "mobile", "one", 20, 20)
        assertTrue(c.valid("one", 21))
        c.resetFor(Any(), "mobile")
        assertFalse(c.valid("one", 21))
    }
    @Test fun failedUdpDoesNotGrantAndIsRetestedLater() {
        val c = QuicEvidenceCache()
        val core = Any()
        c.resetFor(core, "wifi")
        c.record(core, "wifi", "one", 100, null)
        assertFalse(c.valid("one", 101))
        assertNull(c.due(listOf("one"), 101))
        assertEquals("one", c.due(listOf("one"), 180100))
        c.record(core, "wifi", "one", 180101, 50)
        assertTrue(c.valid("one", 180102))
        c.record(core, "wifi", "one", 180103, null)
        assertFalse(c.valid("one", 180104))
    }
}
