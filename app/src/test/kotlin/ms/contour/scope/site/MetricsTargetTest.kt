package ms.contour.scope.site

import org.junit.Assert.*
import org.junit.Test

class MetricsTargetTest {
    @Test fun exactTargetDoesNotAcceptLookalikeHostOrDifferentPage() {
        assertTrue(sameMetricsTarget("https://EXAMPLE.org/", "https://example.org:443/"))
        assertFalse(sameMetricsTarget("https://example.org.evil.test/", "https://example.org/"))
        assertFalse(sameMetricsTarget("https://example.org/ABC", "https://example.org/abc"))
        assertFalse(sameMetricsTarget("https://example.org/?x=1", "https://example.org/?x=2"))
        assertFalse(sameMetricsTarget("http://example.org/", "https://example.org/"))
    }
}
