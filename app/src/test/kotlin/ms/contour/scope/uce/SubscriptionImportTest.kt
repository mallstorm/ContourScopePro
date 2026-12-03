package ms.contour.scope.uce

import android.app.Application
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class SubscriptionImportTest {
    @Test fun subscriptionUrlsAreRecognised() {
        assertNotNull(SubscriptionImport.urlOf("https://example.org/sub/abc"))
        assertNotNull(SubscriptionImport.urlOf(" https://example.org/?token=x "))
        assertNotNull(SubscriptionImport.urlOf("http://example.org/list.txt"))
    }

    @Test fun proxiesAndLinksAreNotSubscriptions() {
        assertNull(SubscriptionImport.urlOf("http://203.0.113.5:8080"))
        assertNull(SubscriptionImport.urlOf("http://203.0.113.5:8080/"))
        assertNull(SubscriptionImport.urlOf("vless://id@host:443?type=grpc"))
        assertNull(SubscriptionImport.urlOf("203.0.113.5:1080"))
        assertNull(SubscriptionImport.urlOf("https://a.org/x\nhttps://b.org/y"))
    }

    @Test fun failureTextHasNoAddress() {
        assertFalse(SubscriptionImport.failure("HTTP 403").contains("://"))
    }

    @Test fun describeMasksSecrets() {
        val o = JSONObject("""{"settings":{"vnext":[{"address":"h","users":[{"id":"u-1","flow":"x"}]}]},
            "streamSettings":{"realitySettings":{"publicKey":"k","shortId":"s","serverName":"sni"}}}""")
        val text = AppRoutes.describe(o).toString()
        assertFalse(text.contains("u-1")); assertFalse(text.contains("\"k\"")); assertFalse(text.contains("\"s\""))
        assertTrue(text.contains("sni")); assertTrue(text.contains("flow"))
    }
}

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class XrayJsonSubscriptionTest {
    private val body = """[
      {"remarks":"DE 1","outbounds":[{"protocol":"vless","settings":{"vnext":[{"address":"de.example.org","port":28,"users":[{"id":"00000000-0000-4000-8000-000000000000","encryption":"none"}]}]},
        "streamSettings":{"network":"grpc","security":"reality","realitySettings":{"serverName":"front.example.org","publicKey":"k"},"grpcSettings":{"serviceName":"s"}}},{"protocol":"freedom"}]},
      {"remarks":"US 1","outbounds":[{"protocol":"freedom"},{"protocol":"vmess","settings":{"vnext":[{"address":"us.example.org","port":443,"users":[{"id":"00000000-0000-4000-8000-000000000001"}]}]}}]}
    ]"""

    @Test fun everyConfigBecomesOneServer() {
        val servers = LinkParser.extract(body, null).mapNotNull { LinkParser.parse(it, "import", true) }.toList()
        assertEquals(2, servers.size)
        assertEquals(listOf("DE 1", "US 1"), servers.map { it.name })
        assertEquals(listOf("de.example.org", "us.example.org"), servers.map { it.host })
        assertTrue(servers.all { it.engine == Engine.XRAY })
    }
}
