package ms.contour.scope

import android.app.Application
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class XrayTlsPolicyTest {
    private val pin = "0123456789abcdef".repeat(4)
    private fun tls(link: String): JSONObject = JSONObject(XrayConfigBuilder.build(link, null).json)
        .getJSONArray("outbounds").getJSONObject(0).getJSONObject("streamSettings").getJSONObject("tlsSettings")
    @Test fun insecureWithoutPinIsRejectedBeforeNativeStart() {
        assertThrows(IllegalArgumentException::class.java) { tls("trojan://fixture@tls.example:443?security=tls&insecure=1") }
    }
    @Test fun validPinUsesNewContract() {
        val settings = tls("trojan://fixture@tls.example:443?security=tls&insecure=1&pcs=$pin")
        assertFalse(settings.getBoolean("allowInsecure"))
        assertEquals(pin, settings.getString("pinnedPeerCertSha256"))
        assertFalse(settings.has("pinnedPeerCertificateChainSha256"))
    }
    @Test fun invalidPinCannotBecomeAnUnpinnedConnection() {
        assertThrows(IllegalArgumentException::class.java) { tls("trojan://fixture@tls.example:443?security=tls&pcs=bad") }
    }
}
