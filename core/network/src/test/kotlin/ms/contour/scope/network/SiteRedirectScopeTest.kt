package ms.contour.scope.network

import java.net.URL
import org.junit.Assert.*
import org.junit.Test

class SiteRedirectScopeTest {
    @Test fun exactHostDefaultHttpsUpgradeAndWwwAliasOnly() {
        val origin=URL("http://example.test/")
        assertTrue(SiteRedirectScope.redirect(origin,origin,URL("https://www.example.test/page")))
        for(value in listOf("https://other.test/","https://sub.example.test/","http://127.0.0.1/","http://example.test:8080/","https://a:b@example.test/","file:///tmp/file"))
            assertFalse(value,SiteRedirectScope.redirect(origin,origin,URL(value)))
        val secure=URL("https://example.test/")
        assertFalse(SiteRedirectScope.redirect(origin,secure,URL("http://example.test/")))
        assertTrue(SiteRedirectScope.redirect(secure,secure,URL("https://example.test/page")))
    }
}
