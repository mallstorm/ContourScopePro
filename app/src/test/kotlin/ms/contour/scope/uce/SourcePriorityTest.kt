package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class SourcePriorityTest {
    private val a = Source("a", "A", "https://example.com/a")
    @Test fun cacheDependsOnSourceUrlProtocolAndCompleteImport() {
        val key = SourceImportCache.key(a, setOf(Protocol.HTTP))
        assertFalse(SourceImportCache.usable(a, key))
        val cached = a.copy(etag = "W/\"x\"", received = 10, importKey = key)
        assertTrue(SourceImportCache.usable(cached, key))
        assertFalse(SourceImportCache.usable(cached, SourceImportCache.key(a, setOf(Protocol.SOCKS5))))
        assertFalse(SourceImportCache.usable(cached, SourceImportCache.key(a.copy(url = "https://example.com/b"), setOf(Protocol.HTTP))))
        assertFalse(SourceImportCache.usable(cached, SourceImportCache.key(a.copy(defaultProtocol = Protocol.HTTP), setOf(Protocol.HTTP))))
        assertFalse(SourceImportCache.usable(cached, SourceImportCache.key(a, setOf(Protocol.HTTP), 50)))
        assertFalse(SourceImportCache.usable(cached.copy(received = 0), key))
    }
    @Test fun exclusiveWorkingAndNewSourcesArePrioritizedWithoutDroppingOthers() {
        val fresh = a.copy(id = "fresh")
        val proven = a.copy(id = "proven", checked = 10, working = 4)
        val low = a.copy(id = "low", checked = 100, working = 1)
        val failed = a.copy(id = "failed", errors = 2)
        val rows = SourcePriority.order(listOf(low, failed, fresh, proven), mapOf("proven" to 3))
        assertEquals(listOf("proven", "fresh", "low", "failed"), rows.map { it.id })
    }
}
