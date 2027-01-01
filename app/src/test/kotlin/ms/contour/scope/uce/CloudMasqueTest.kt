package ms.contour.scope.uce

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[33])
class CloudMasqueTest {
    private fun profile():JSONObject {
        val pair=java.security.KeyPairGenerator.getInstance("EC").apply { initialize(256) }.generateKeyPair()
        val pub=java.util.Base64.getEncoder().encodeToString(pair.public.encoded)
        val private="MHcCAQEEIODavtuhE9FYvDCW/KH3e3TJxWckq2AVwEweh7WJBGhDoAoGCCqGSM49AwEHoUQDQgAE0GeQmo3SOiHe7AmHSbZS31mikQAiNw3fgGkjlSgmQnLK+tFrt3k96yA4KzjNwu5lmnVfmbHYIdLjWPwTPPjWuQ==" // throwaway SEC1 test key, not enrolled
        return JSONObject().put("private_key",private).put("endpoint_pub_key","-----BEGIN PUBLIC KEY-----\n$pub\n-----END PUBLIC KEY-----")
            .put("endpoint_v4","162.159.198.1").put("endpoint_h2_v4","162.159.198.2").put("ipv4","172.16.0.2")
            .put("ipv6","2606:4700:110::1").put("id","fixture").put("access_token","fixture-secret")
    }
    @Test fun independentProfileIsPrivateAndOnlyUsesExistingCardsRelay() {
        val raw=profile()
        val s=CloudWarp.importProfile(raw.toString())
        assertTrue(CloudMasque.isProfile(s))
        assertTrue(CloudWarp.isProfile(s))
        assertEquals(Protocol.WARP_MASQUE,s.protocol)
        assertTrue(s.hasSecret)
        assertTrue(AppRoutes.relayed(s.protocol))
        assertFalse(SelectionRules.vpnCapable(s))
        assertEquals("162.159.198.1",s.host)
        val stored=JSONObject(CloudMasque.decode(s))
        assertEquals("fixture-secret",stored.getString("access_token"))
    }
    @Test fun rejectsUnknownDestinationsPinsAndIgnoresExternalHookFields() {
        val raw=profile()
        assertTrue(runCatching { CloudMasque.importProfile(JSONObject(raw.toString()).put("endpoint_v4","127.0.0.1").toString()) }.isFailure)
        assertTrue(runCatching { CloudMasque.importProfile(JSONObject(raw.toString()).put("endpoint_h2_v4","192.0.2.1").toString()) }.isFailure)
        assertTrue(runCatching { CloudMasque.importProfile(JSONObject(raw.toString()).put("endpoint_pub_key","not a pin").toString()) }.isFailure)
        val s=CloudMasque.importProfile(raw.put("on_connect","outside-command").toString())
        assertFalse(JSONObject(CloudMasque.decode(s)).has("on_connect"))
        assertTrue(CloudMasque.validEndpoint("2606:4700:103::2"))
        assertFalse(CloudMasque.validEndpoint("2606:4700:100::1"))
    }
}
