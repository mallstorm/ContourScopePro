package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33])
class CloudWarpTest {
    private val key = java.util.Base64.getEncoder().encodeToString(ByteArray(32) { 1 })
    private val peerKey = java.util.Base64.getEncoder().encodeToString(ByteArray(32) { 2 })
    private fun profile(host: String = "162.159.192.44", allowed:String = "0.0.0.0/0, ::/0") =
        "[Interface]\nPrivateKey = $key\nAddress = 172.16.0.2/32\n[Peer]\nPublicKey = $peerKey\nAllowedIPs = $allowed\nEndpoint = $host:2408\nReserved = 1, 2, 3\n"

    @Test fun encryptedUserProfileReusesExistingWireGuardEndpoint() {
        val server = CloudWarp.importProfile(profile())
        assertTrue(CloudWarp.isProfile(server))
        assertTrue(server.hasSecret)
        assertEquals(Protocol.WIREGUARD,server.protocol)
        assertEquals(CloudWarp.SOURCE,server.sourceId)
        assertEquals(server.fingerprint, CloudWarp.importProfile(profile()).fingerprint)
        val config = org.json.JSONObject(ms.contour.scope.keys.SingBoxConfig.build(server.link, 1080))
        val endpoint = config.getJSONArray("endpoints").getJSONObject(0)
        assertEquals("wireguard", endpoint.getString("type"))
        assertFalse(config.has("tun"))
        assertEquals("[1,2,3]",endpoint.getJSONArray("peers").getJSONObject(0).getJSONArray("reserved").toString())
    }
    @Test fun refusesArbitraryGatewayIncompleteProfileAndFakeName() {
        for (raw in listOf(profile("127.0.0.1"),profile("example.com"),profile(allowed = "10.0.0.0/8"),profile().replace(key,"bad"))) {
            assertTrue(runCatching { CloudWarp.importProfile(raw) }.isFailure)
        }
        val s = CloudWarp.importProfile(profile())
        assertFalse(CloudWarp.isProfile(s.copy(sourceId="own")))
        assertFalse(CloudWarp.isProfile(s.copy(userProvided=false)))
        assertTrue(CloudWarp.validEndpoint("2606:4700:100::1"))
        assertFalse(CloudWarp.validEndpoint("2606:4700:102::1"))
    }
    @Test fun enrollmentFixtureBuildsPrivateProfileAndPreservesReservedBytes() {
        val reply = org.json.JSONObject().put("tunnel_type","wireguard").put("config",
            org.json.JSONObject().put("client_id","AQID").put("interface",
                org.json.JSONObject().put("addresses",org.json.JSONObject().put("v4","172.16.0.2").put("v6","2606:4700:110:abcd::1")))
                .put("peers",org.json.JSONArray().put(org.json.JSONObject().put("public_key",peerKey)
                    .put("endpoint",org.json.JSONObject().put("host","engage.cloudflareclient.com:2408")))))
        val raw = CloudWarpEnrollment.profile(key,reply)
        val record = CloudWarp.importProfile(raw)
        assertTrue(CloudWarp.isProfile(record))
        assertTrue(raw.contains("Reserved = 1,2,3"))
        val request = CloudWarpEnrollment.request(peerKey,"2027-01-01T00:00:00Z")
        assertEquals(peerKey,request.getString("key"))
        assertFalse(request.toString().contains(key))
        assertFalse(request.has("license"))
        assertEquals("13.0.0",CloudWarpEnrollment.request(peerKey,"2027-01-01T00:00:00Z","13.0.0").getString("os_version"))
        reply.getJSONObject("config").getJSONObject("interface").getJSONObject("addresses").put("v6",org.json.JSONObject.NULL)
        val v4Only = CloudWarpEnrollment.profile(key,reply)
        assertFalse(v4Only.contains("::/0"))
        assertTrue(CloudWarp.isProfile(CloudWarp.importProfile(v4Only)))
    }
    @Test fun cloudflareTraceMustProveWarpAndValidExit() {
        val trace = "ip=203.0.113.10\nloc=GB\nwarp=on\n"
        assertEquals("203.0.113.10",CloudWarp.parseTrace(200,trace)?.ip)
        assertNotNull(CloudWarp.parseTrace(200,trace.replace("warp=on","warp=plus")))
        assertNull(CloudWarp.parseTrace(200,trace.replace("warp=on","warp=off")))
        assertNull(CloudWarp.parseTrace(500,trace))
        assertNull(CloudWarp.parseTrace(200,trace+"warp=off\n"))
        assertNull(CloudWarp.parseTrace(200,trace.replace("203.0.113.10","not:an:ip")))
        assertNull(CloudWarp.parseTrace(200,"location=GB\nwarp=on\n"))
    }
}
