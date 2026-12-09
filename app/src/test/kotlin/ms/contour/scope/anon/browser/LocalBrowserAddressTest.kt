package ms.contour.scope.anon.browser

import org.junit.Assert.*
import org.junit.Test

class LocalBrowserAddressTest {
    @Test fun canonicalizesPortAndIDNsWithoutResolving() {
        assertEquals("https://xn--e1afmkfd.xn--p1ai/%D0%B0", BrowserAddress.parse("пример.рф/а")?.url)
        assertEquals("https://example.com:443/a", BrowserAddress.parse("ExAmPlE.CoM.:443/a")?.url)
        assertEquals("http://example.com:80/a", BrowserAddress.parse("http://example.com:80/a")?.url)
        assertNull(BrowserAddress.parse("https://example.com:80/a"))
        assertNull(BrowserAddress.parse("torhost.onion:8080/a"))
    }

    @Test fun recognizesPrivateNetworksWithoutUsingSystemSearch() {
        val onion = requireNotNull(BrowserAddress.parse("name.onion", search = true))
        val i2p = requireNotNull(BrowserAddress.parse("host.i2p./path", search = true))
        assertEquals("http://name.onion/", onion.url)
        assertEquals("tor", onion.modeHint)
        assertEquals("i2p", i2p.modeHint)
        assertTrue(LocalBrowserMode.TOR.allows(onion.host))
        assertFalse(LocalBrowserMode.WEB.allows(onion.host))
        assertFalse(LocalBrowserMode.TOR.allows(i2p.host))
        assertFalse(LocalBrowserMode.I2P.allows("example.com"))
        assertTrue(LocalBrowserMode.TOR.allows("example.com"))
        assertNull(BrowserAddress.parse("not an address.onion", search = true))
        assertEquals("www.google.com", BrowserAddress.parse("погода в москве", search = true)?.host)
        assertNull(BrowserAddress.parse("погода в москве"))
    }

    @Test fun rejectsUnsafeLocalAndAmbiguousAddresses() {
        listOf(
            "javascript:alert(1)", "file:///data/example", "data:text/html,test", "intent://example.com",
            "http://u:p@example.com", "//example.com", "https://example.com%2F.test",
            "https://example.com\\@other.com", "http://127.0.0.1", "http://[::1]",
            "http://host.home.arpa", "http://localhost", "http://example.com:443",
            "https://exa\nmple.com", "https://example.com:99999"
        ).forEach { assertNull(it, BrowserAddress.parse(it)) }
    }
}
