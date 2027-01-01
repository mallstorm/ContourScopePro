package ms.contour.scope.uce

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import ms.contour.scope.network.SafeHttpsPost
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.net.InetAddress

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28], application=Application::class)
class CloudRegistrationRouteTest {
    private val proxy=SafeHttpsPost.LocalProxy(18765,"warp","fixture-pass")
    private val profile=LinkParser.parse("vless://11111111-2222-4333-8444-555555555555@fixture.example:443?encryption=none&security=tls&sni=fixture.example&type=tcp#fixture", "own", true)!!

    @Test fun temporaryAuthenticatedInletHasOnlyExactVlessExitAndDeny() {
        val json=CloudRegistrationRoute.config(profile,InetAddress.getByName("198.51.100.3"),proxy)
        assertFalse(json.has("dns"))
        val inbounds=json.getJSONArray("inbounds")
        assertEquals(1,inbounds.length())
        val input=inbounds.getJSONObject(0)
        assertEquals("http",input.getString("protocol"))
        assertEquals("127.0.0.1",input.getString("listen"))
        assertEquals(proxy.port,input.getInt("port"))
        assertEquals("fixture-pass",input.getJSONObject("settings").getJSONArray("accounts").getJSONObject(0).getString("pass"))
        assertFalse(input.getJSONObject("settings").getBoolean("allowTransparent"))
        val out=json.getJSONArray("outbounds")
        assertEquals(2,out.length())
        assertEquals("blackhole",out.getJSONObject(0).getString("protocol"))
        assertEquals("vless",out.getJSONObject(1).getString("protocol"))
        assertEquals("198.51.100.3",out.getJSONObject(1).getJSONObject("settings").getJSONArray("vnext").getJSONObject(0).getString("address"))
        val routing=json.getJSONObject("routing")
        assertEquals("AsIs",routing.getString("domainStrategy"))
        val rules=routing.getJSONArray("rules")
        val allow=rules.getJSONObject(0)
        assertEquals("full:api.cloudflareclient.com",allow.getJSONArray("domain").getString(0))
        assertEquals("443",allow.getString("port"))
        assertEquals("tcp",allow.getString("network"))
        assertEquals(out.getJSONObject(1).getString("tag"),allow.getString("outboundTag"))
        assertEquals(out.getJSONObject(0).getString("tag"),rules.getJSONObject(1).getString("outboundTag"))
    }

    @Test fun onlyOwnVlessProfilesAreOfferedAndPlaintextIsDenied() {
        assertTrue(CloudRegistrationRoute.eligible(profile))
        assertFalse(CloudRegistrationRoute.eligible(profile.copy(userProvided=false)))
        assertFalse(CloudRegistrationRoute.eligible(profile.copy(blocked=true)))
        val insecure=LinkParser.parse(profile.link.replace("security=tls","security=none"),"own",true)!!
        assertFalse(CloudRegistrationRoute.eligible(insecure))
        assertTrue(runCatching { CloudRegistrationRoute.config(insecure,InetAddress.getByName("198.51.100.3"),proxy) }.isFailure)
        assertFalse(proxy.toString().contains(proxy.password))
    }

    @Test fun registrationCatalogueContainsOwnProfilesNotScannerEntries() {
        val db=UceDatabase(ApplicationProvider.getApplicationContext<Application>(), AesCipher(ByteArray(32){1}),null)
        try {
            val other=LinkParser.parse(profile.link.replace("fixture.example","second.example"),"scan",false)!!
            val blocked=LinkParser.parse(profile.link.replace("fixture.example","third.example"),"own",true)!!
            db.insert(listOf(profile,other,blocked))
            db.idOf(blocked.fingerprint)?.let { id -> db.byId(id)?.let { db.block(it, "fixture") } }
            assertEquals(listOf(profile.fingerprint),db.warpRegistrationServers().map { it.fingerprint })
        } finally { db.close() }
    }
}
