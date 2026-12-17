package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class SourceCardsTest {
    private val source = Source("example", "Example", "https://example.com/list")

    @Test fun enabledIsNotTheSameAsLoadedOrVerified() {
        assertEquals("Ещё не загружен", sourceHealthLabel(source))
        val loaded = source.copy(fetchedAt = 1, received = 9, httpStatus = 200)
        assertEquals("Список загружен", sourceHealthLabel(loaded))
        assertEquals("Серверы не проверены", sourceChecksLabel(loaded))
        assertEquals("Рабочих 36 из 647 (5%)", sourceChecksLabel(loaded.copy(checked = 647, working = 36)))
    }

    @Test fun errorFilterDoesNotTreatDisabledSourcesAsActiveIncidents() {
        val broken = source.copy(errors = 3)
        assertTrue(SourceFilter.ISSUES.includes(broken))
        assertEquals("Недоступен", sourceHealthLabel(broken))
        assertTrue(SourceFilter.ISSUES.includes(source.copy(fetchedAt = 1)))
        assertFalse(SourceFilter.ISSUES.includes(broken.copy(enabled = false)))
        assertFalse(SourceFilter.ENABLED.includes(broken.copy(enabled = false)))
    }
}
