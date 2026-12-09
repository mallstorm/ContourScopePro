package ms.contour.scope.keys

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33])
class OpenVpnProfileTest {
    private val base = "client\nremote vpn.example 443 tcp-client\n<ca>\nCA fixture\n</ca>\n"

    @Test fun importKeepsCertificateIdentityAndTransport() {
        val raw = base + "remote-cert-tls server\nverify-x509-name service.example name\n" +
            "tls-version-min 1.3\ndata-ciphers AES-256-GCM:AES-128-GCM\n"
        val item = SingBoxConfig.importProfile(raw)
        assertEquals(443, item.port)
        val endpoint = OpenVpnProfile.parse(raw).endpoint()
        assertEquals("tcp", endpoint.getString("network"))
        val tls = endpoint.getJSONObject("tls")
        assertEquals("service.example", tls.getString("server_name"))
        assertEquals("name", tls.getString("server_name_type"))
        assertEquals("server", tls.getString("remote_certificate_tls"))
        assertEquals("1.3", tls.getString("version_min"))
        assertEquals(2, endpoint.getJSONArray("data_ciphers").length())
    }

    @Test fun tlsAuthNeverGuessesDirection() {
        val raw = base + "<tls-auth>\nfixture\n</tls-auth>\n"
        val wrap = OpenVpnProfile.parse(raw).endpoint().getJSONObject("tls").getJSONObject("control_wrap")
        assertFalse(wrap.has("direction"))
        val set = OpenVpnProfile.parse(raw + "key-direction 1").endpoint().getJSONObject("tls").getJSONObject("control_wrap")
        assertEquals("client", set.getString("direction"))
    }

    @Test fun refusesUntranslatedSettingsBeforeImport() {
        for (extra in listOf(
            "AUTH-USER-PASS credentials.txt", "up external-script", "remote-cert-eku serverAuth",
            "remote alternative.example 1194", "<cert>\nfixture\n</cert>", "ca external.crt",
            "key-direction 1", "tls-verify external-script", "<connection>\nremote hidden\n</connection>",
        )) {
            assertThrows(extra, IllegalArgumentException::class.java) {
                SingBoxConfig.importProfile(base + extra)
            }
        }
        assertThrows(IllegalArgumentException::class.java) {
            SingBoxConfig.importProfile(base.replace(" 443 ", " 65536 "))
        }
    }

    @Test fun invalidSettingsDoNotAppearInImportError() {
        val error = assertThrows(IllegalArgumentException::class.java) {
            SingBoxConfig.importProfile(base + "auth-user-pass private-file-do-not-disclose")
        }
        assertFalse(error.message.orEmpty().contains("private-file"))
    }
}
