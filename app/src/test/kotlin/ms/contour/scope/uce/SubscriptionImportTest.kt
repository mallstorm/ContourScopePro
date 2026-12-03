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
