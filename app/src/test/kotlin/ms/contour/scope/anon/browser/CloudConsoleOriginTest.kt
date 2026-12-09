package ms.contour.scope.anon.browser

import org.junit.Assert.*
import org.junit.Test

class CloudConsoleOriginTest {
    @Test fun acceptsDedicatedHttpsOriginAndNormalizesDefaultPort() {
        val console = CloudConsoleOrigin.parse(" HTTPS://Tor.Example:443/ ")!!
        assertEquals("https://tor.example/", console.url)
        assertTrue(console.permits("https://tor.example/vnc.html?resize=scale"))
        assertTrue(console.permits("https://TOR.example:443/"))
        assertTrue(console.matchesAuthHost("TOR.example:443"))
        assertFalse(console.matchesAuthHost("tor.example:8080"))
    }

    @Test fun rejectsCredentialsUnexpectedPathAndAmbiguousOrigin() {
        for (invalid in listOf(
            "https://user:pass@tor.example", "https://tor.example/websockify", "https://tor.example?token=secret",
            "https://tor.example/#secret", "http://tor.example", "file:///tmp/console",
            "https://tor.example.", "https://tor.example:", "https://tor.example:0443",
            "https://tor.example:65536", "https://good.example\\@bad.example/", "https://tor.example/%2F"
        )) assertNull(invalid, CloudConsoleOrigin.parse(invalid))
    }

    @Test fun rejectsNavigationBetweenModesAndWithinOtherPorts() {
        val console = CloudConsoleOrigin.parse("https://tor.example")!!
        for (outside in listOf(
            "https://i2p.example", "https://tor.example.attacker.invalid", "https://tor.example:8443",
            "https://tor.example@other.invalid", "http://tor.example", "javascript:void(0)", "https://target.i2p"
        )) assertFalse(outside, console.permits(outside))
        assertFalse(CloudConsoleEndpoints(console, CloudConsoleOrigin.parse("https://TOR.example:443/")).distinct())
        assertTrue(CloudConsoleEndpoints(console, CloudConsoleOrigin.parse("https://i2p.example")).distinct())
        assertTrue(CloudConsoleEndpoints(console, null).distinct())
    }
}
