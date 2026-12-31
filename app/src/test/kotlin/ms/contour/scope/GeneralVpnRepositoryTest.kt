package ms.contour.scope

import android.app.Application
import android.util.Base64
import ms.contour.scope.network.SafeHttp
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class GeneralVpnRepositoryTest {
    private fun link(host: String, name: String="Profile") =
        "vless://11111111-1111-4111-8111-111111111111@$host:443?security=tls&type=ws#"+name
    private class Vault : GeneralVpnRepository.Secrets {
        val data=HashMap<String,String>()
        override fun get(key: String)=data[key].orEmpty()
        override fun put(key: String,value: String) { data[key]=value }
    }
    private class Catalogue : GeneralVpnRepository.Profiles {
        val data=LinkedHashMap<String,Pair<String,XrayProfileStore.Info>>()
        var selected="manual"
        init {
            val info=XrayProfileStore.Info().apply { id="manual";name="Manual";type="VLESS";endpoint="manual.example:443";configured=true }
            data["manual"]="manual" to info
        }
        override fun all()=data.values.map {it.second}
        override fun insert(raw: String): Pair<String,Boolean> {
            val parsed=XrayProfileParser.parse(raw)
            val key=parsed.type+"|"+parsed.endpoint+"|"+(parsed.outbound?.toString()?:parsed.fullConfig?.toString())
            data.entries.firstOrNull {it.value.first==key}?.let {return it.key to false}
            val profileId="id"+data.size
            data[profileId]=key to XrayProfileStore.Info().apply {
                id=profileId;name=parsed.name;type=parsed.type;endpoint=parsed.endpoint;configured=true
            }
            return profileId to true
        }
    }
    @Test fun plainBase64AndJsonUseExistingParserAndRejectMixedInvalidBatch() {
        val one=link("one.example")
        assertEquals(1,GeneralVpnRepository.parse(one+"\n"+one).size)
        val encoded=Base64.encodeToString((one+"\n"+link("two.example")).toByteArray(),Base64.NO_WRAP)
        assertEquals(2,GeneralVpnRepository.parse(encoded).size)
        val json="""{"outbounds":[{"protocol":"trojan","settings":{"servers":[{"address":"three.example","port":443,"password":"fixture"}]}}]}"""
        assertEquals(listOf(json),GeneralVpnRepository.parse(json))
        assertThrows(IllegalArgumentException::class.java){GeneralVpnRepository.parse(one+"\ninvalid profile")}
        assertThrows(IllegalArgumentException::class.java){GeneralVpnRepository.parse(link("err.example","subscription%20expired"))}
    }
    @Test fun subscriptionsKeepStableIdsSelectionAndManualProfilesOnRefreshRemoveAndFailure() {
        val vault=Vault();val profiles=Catalogue();var body=link("one.example")
        var fail=false;var calls=0
        val repo=GeneralVpnRepository.forTest(profiles,vault) { calls++
            if(fail)SafeHttp.Response(503,ByteArray(0),SafeHttp.Failure.HTTP)
            else SafeHttp.Response(200,body.toByteArray())
        }
        val url="https://sub.example/list?token=fixture-secret"
        assertEquals(1,repo.import(url,"Private").added)
        val source=repo.sources().single();val id=source.members.single()
        assertEquals("sub.example",source.host);assertFalse(source.toString().contains("fixture-secret"))
        assertEquals("manual",profiles.selected)
        assertEquals(0,repo.refresh(source.id).added);assertEquals(id,repo.sources().single().members.single())
        fail=true;assertThrows(IllegalArgumentException::class.java){repo.refresh(source.id)}
        assertEquals(id,repo.sources().single().members.single());assertEquals(2,profiles.all().size)
        fail=false;body=link("two.example")
        repo.refresh(source.id)
        assertEquals(3,profiles.all().size);assertEquals("manual",profiles.selected)
        assertTrue(profiles.data.containsKey(id))
        repo.remove(source.id);assertTrue(repo.sources().isEmpty());assertEquals(3,profiles.all().size)
        assertEquals(4,calls)
    }
    @Test fun requestHasStrictTlsRedirectAndSizePolicy() {
        val r=GeneralVpnRepository.downloadRequest("https://sub.example/list?token=fixture")
        assertTrue(r.requireHttps);assertFalse(r.privateRedirects);assertTrue(r.userProvided)
        assertEquals(2*1024*1024,r.maxBytes);assertEquals(3,r.maxRedirects)
        assertEquals(30000L,r.deadlineMs);assertFalse(r.truncate)
    }
    @Test fun badUrlDoesNotFetchOrWriteAndBadBodyDoesNotPartiallyImport() {
        val profiles=Catalogue();val vault=Vault();var calls=0
        val repo=GeneralVpnRepository.forTest(profiles,vault){calls++;SafeHttp.Response(200,(link("valid.example")+"\nbroken").toByteArray())}
        for(url in listOf("http://sub.example/list","https://user:password@sub.example/list","https://sub.example/list#token")) {
            assertThrows(IllegalArgumentException::class.java){repo.import(url,"")}
        }
        assertEquals(0,calls);assertTrue(vault.data.isEmpty())
        assertThrows(IllegalArgumentException::class.java){repo.import("https://sub.example/list","")}
        assertEquals(1,profiles.all().size);assertTrue(vault.data.isEmpty())
    }
    @Test fun fullUrlOnlyReachesSecretsAbstractionNotPublicSourceAndManualImportCreatesNoSource() {
        val profiles=Catalogue();val vault=Vault()
        val repo=GeneralVpnRepository.forTest(profiles,vault){SafeHttp.Response(200,link("one.example").toByteArray())}
        repo.import(link("manual2.example"),"")
        assertTrue(repo.sources().isEmpty());assertTrue(vault.data.isEmpty())
        repo.import("https://sub.example/private?token=never-display","Source")
        assertTrue(vault.data.values.single().contains("never-display"))
        assertFalse(repo.sources().toString().contains("never-display"))
    }
}
