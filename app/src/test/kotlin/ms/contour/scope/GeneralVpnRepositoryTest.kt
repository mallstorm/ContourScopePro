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
        override fun has(key: String)=data.containsKey(key)
    }
    private class Catalogue : GeneralVpnRepository.Profiles {
        val data=LinkedHashMap<String,Pair<String,XrayProfileStore.Info>>()
        var selected="manual"
        init {
            val info=XrayProfileStore.Info().apply { id="manual";name="Manual";type="VLESS";endpoint="manual.example:443";configured=true }
            data["manual"]="manual" to info
        }
        override fun all()=data.values.map {it.second}
        override fun delete(id:String)=data.remove(id)!=null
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
    @Test fun plainBase64AndJsonUseExistingParserAndCountMixedInvalidEntries() {
        val one=link("one.example")
        assertEquals(1,GeneralVpnRepository.parse(one+"\n"+one).size)
        val encoded=Base64.encodeToString((one+"\n"+link("two.example")).toByteArray(),Base64.NO_WRAP)
        assertEquals(2,GeneralVpnRepository.parse(encoded).size)
        val json="""{"outbounds":[{"protocol":"trojan","settings":{"servers":[{"address":"three.example","port":443,"password":"fixture"}]}}]}"""
        assertEquals(listOf(json),GeneralVpnRepository.parse(json))
        assertEquals(1,GeneralVpnRepository.parseBatch(one+"\ninvalid profile").skipped)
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
        assertEquals(1,repo.importProfiles(url,"Private").added)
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
    @Test fun safeErrorsNeverExposeProviderUrlOrPassword() {
        val secret="https://sub.example/private?token=secret"
        assertFalse(GeneralVpnRepository.failure(IllegalArgumentException(secret)).contains(secret))
        assertTrue(GeneralVpnRepository.failure(IllegalArgumentException("Подписка недоступна: HTTP 403")).contains("403"))
    }
    @Test fun requestHasStrictTlsRedirectAndSizePolicy() {
        val r=GeneralVpnRepository.downloadRequest("https://sub.example/list?token=fixture")
        assertTrue(r.requireHttps);assertFalse(r.privateRedirects);assertTrue(r.userProvided)
        assertEquals(2*1024*1024,r.maxBytes);assertEquals(3,r.maxRedirects)
        assertEquals(30000L,r.deadlineMs);assertFalse(r.truncate)
    }
    @Test fun badUrlDoesNotFetchOrWriteAndMixedBodyImportsOnlySupported() {
        val profiles=Catalogue();val vault=Vault();var calls=0
        val repo=GeneralVpnRepository.forTest(profiles,vault){calls++;SafeHttp.Response(200,(link("valid.example")+"\nbroken").toByteArray())}
        for(url in listOf("http://sub.example/list","https://user:password@sub.example/list","https://sub.example/list#token")) {
            assertThrows(IllegalArgumentException::class.java){repo.importProfiles(url,"")}
        }
        assertEquals(0,calls);assertTrue(vault.data.isEmpty())
        assertEquals(1,repo.importProfiles("https://sub.example/list","").skipped)
        assertEquals(2,profiles.all().size);assertEquals(1,repo.sources().size)
    }
    @Test fun partialMixedRefreshKeepsPreviousAssociationsAndAllInvalidPreservesEverything() {
        val profiles=Catalogue();val vault=Vault();var body=link("one.example")
        val repo=GeneralVpnRepository.forTest(profiles,vault){SafeHttp.Response(200,body.toByteArray())}
        repo.importProfiles("https://sub.example/list","Source")
        val source=repo.sources().single();val previous=source.members
        val mixed=link("two.example")+"\n# heading\nhy2://unsupported.example:443\n"+link("err.example","subscription%20expired")
        body=Base64.encodeToString(mixed.toByteArray(),Base64.NO_WRAP)
        val result=repo.refresh(source.id)
        assertEquals(1,result.found);assertEquals(2,result.skipped)
        assertTrue(repo.sources().single().members.containsAll(previous))
        assertEquals(2,repo.sources().single().members.size)
        val snapshot=vault.data.toMap();val before=profiles.all().map{it.id}
        body="unusable text"
        assertThrows(IllegalArgumentException::class.java){repo.refresh(source.id)}
        assertEquals(snapshot,vault.data);assertEquals(before,profiles.all().map{it.id})
    }
    @Test fun existingUnreadableSecureEntryIsNotReplaced() {
        val profiles=Catalogue()
        var writes=0
        val secret=object:GeneralVpnRepository.Secrets {
            override fun has(key:String)=true
            override fun get(key:String)=""
            override fun put(key:String,value:String){writes++}
        }
        val repo=GeneralVpnRepository.forTest(profiles,secret){throw AssertionError("must not fetch")}
        assertThrows(IllegalStateException::class.java){repo.importProfiles("https://sub.example/list","")}
        assertEquals(0,writes);assertEquals(1,profiles.all().size)
    }
    @Test fun fullUrlOnlyReachesSecretsAbstractionNotPublicSourceAndManualImportCreatesNoSource() {
        val profiles=Catalogue();val vault=Vault()
        val repo=GeneralVpnRepository.forTest(profiles,vault){SafeHttp.Response(200,link("one.example").toByteArray())}
        repo.importProfiles(link("manual2.example"),"")
        assertTrue(repo.sources().isEmpty());assertTrue(vault.data.isEmpty())
        repo.importProfiles("https://sub.example/private?token=never-display","Source")
        assertTrue(vault.data.values.single().contains("never-display"))
        assertFalse(repo.sources().toString().contains("never-display"))
    }

    private fun sentinel(label: String = "ОШИБКА_ИМПОРТА_КЛЮЧА") =
        "vless://11111111-1111-4111-8111-111111111111@0.com:288?security=reality&type=grpc#"+label
    private fun response(body:String)=SafeHttp.Response(200,body.toByteArray())

    @Test fun observedSentinelEncodedAndUnicodeFormsAreRejectedWithoutOrdinaryNameFalsePositives() {
        val labels=listOf("ОШИБКА_ИМПОРТА_КЛЮЧА","ошибка—импорта‐ключа",
            java.net.URLEncoder.encode("⚠️ Ошибка импорта ключа!","UTF-8"),
            java.net.URLEncoder.encode(java.net.URLEncoder.encode("ОШИБКА_ИМПОРТА_КЛЮЧА","UTF-8"),"UTF-8"),
            "ОШИБКА%20ИМПОРТА%20КЛЮЧА%20Provider","Error")
        for(label in labels) {
            val batch=GeneralVpnRepository.parseBatch(sentinel(label)+"\n"+link("valid.example","Frankfurt-1"))
            assertEquals(label,1,batch.placeholders);assertEquals(label,1,batch.profiles.size)
        }
        for(label in listOf("Error-Research","Subscription-Expired-Backup","Ошибка-импорта-тестовый-сервер","Error")) {
            assertEquals(label,1,GeneralVpnRepository.parse(link("valid.example",label)).size)
        }
        assertEquals(1,GeneralVpnRepository.parse(sentinel("Europe-1")).size)
        assertThrows(IllegalArgumentException::class.java){GeneralVpnRepository.parse(sentinel())}
        assertThrows(IllegalArgumentException::class.java){GeneralVpnRepository.parse("ОШИБКА_ИМПОРТА_КЛЮЧА")}
    }

    @Test fun subscriptionRetriesEstablishedFormatAfterUnusableSuccessfulResponse() {
        val profiles=Catalogue();val vault=Vault();val calls=mutableListOf<SafeHttp.Request>()
        val url="https://sub.example/list?token=fixture-secret"
        val repo=GeneralVpnRepository.forTest(profiles,vault){request->
            calls+=request
            if(calls.size==1)response(sentinel()) else response(link("valid.example","Real"))
        }
        val result=repo.importProfiles(url,"Provider")
        assertEquals(1,result.added);assertTrue(result.retried);assertEquals(2,calls.size)
        assertEquals(listOf("ContourScope-UCE/1","v2rayNG/1.8.29"),calls.map{it.headers["User-Agent"]})
        assertTrue(calls.all{it.url==url && it.requireHttps && !it.privateRedirects})
        assertEquals(1,repo.sources().single().members.size);assertEquals("manual",profiles.selected)
        assertFalse(profiles.all().any{it.endpoint=="0.com:288"})
    }

    @Test fun repeatedSentinelManualFailureAndRefreshPreserveCatalogueSelectionAndSecrets() {
        val profiles=Catalogue();val vault=Vault();var body=link("valid.example");var calls=0
        val repo=GeneralVpnRepository.forTest(profiles,vault){calls++;response(body)}
        val url="https://sub.example/list?token=fixture-secret"
        repo.importProfiles(url,"Provider")
        val before=profiles.all().map{it.id};val snapshot=vault.data.toMap()
        body=Base64.encodeToString(sentinel().toByteArray(),Base64.NO_WRAP)
        val e=assertThrows(IllegalArgumentException::class.java){repo.refresh(repo.sources().single().id)}
        assertTrue(GeneralVpnRepository.failure(e).contains("Ошибка импорта ключа"))
        assertFalse(GeneralVpnRepository.failure(e).contains("fixture-secret"))
        assertEquals(3,calls)
        assertThrows(IllegalArgumentException::class.java){repo.importProfiles(sentinel(),"")}
        assertEquals(3,calls);assertEquals(before,profiles.all().map{it.id});assertEquals(snapshot,vault.data);assertEquals("manual",profiles.selected)
        val e2=assertThrows(IllegalArgumentException::class.java){repo.importProfiles("https://sub.example/new","")}
        assertTrue(GeneralVpnRepository.failure(e2).contains("Ошибка импорта ключа"))
        assertEquals(5,calls);assertEquals(snapshot,vault.data)
    }

    @Test fun mixedSentinelSkippedWithoutRetryAndHttp403DoesNotRetry() {
        val profiles=Catalogue();val vault=Vault();var calls=0;var auth=false
        val repo=GeneralVpnRepository.forTest(profiles,vault){calls++
            if(auth)SafeHttp.Response(403,ByteArray(0),SafeHttp.Failure.HTTP, "fixture-secret")
            else response(Base64.encodeToString((sentinel()+"\n"+link("valid.example")).toByteArray(),Base64.NO_WRAP))
        }
        val result=repo.importProfiles("https://sub.example/list","")
        assertEquals(1,calls);assertEquals(1,result.added);assertEquals(1,result.skipped);assertEquals(1,result.placeholders);assertFalse(result.retried)
        auth=true
        val e=assertThrows(IllegalArgumentException::class.java){repo.refresh(repo.sources().single().id)}
        assertEquals(2,calls);assertEquals("Подписка недоступна: HTTP 403",GeneralVpnRepository.failure(e))
        assertEquals(2,profiles.all().size)
    }

    @Test fun jsonArrayProviderRemarksInspectedWithoutRejectingRealConfigs() {
        fun config(host:String,remarks:String)="""{"remarks":"$remarks","outbounds":[{"protocol":"vless","settings":{"vnext":[{"address":"$host","port":288,"users":[{"id":"11111111-1111-4111-8111-111111111111"}]}]}}]}"""
        val batch=GeneralVpnRepository.parseBatch("["+config("0.com","ОШИБКА_ИМПОРТА_КЛЮЧА")+","+config("valid.example","Europe")+"]")
        assertEquals(1,batch.placeholders);assertEquals(1,batch.profiles.size)
        assertTrue(batch.profiles.single().contains("valid.example"))
    }

    @Test fun mixedGeneralSubscriptionRecognizesRealSingBoxAndXrayUris() {
        val hy="hysteria2://pass123@h.example:443?sni=real.example&obfs=salamander&obfs-password=obfs123#Hy"
        val tuic="tuic://00000000-0000-4000-8000-000000000001@tuic.example:443?password=pw123&sni=cert.example"
        val body=link("x.example")+"\n"+hy+"\n"+tuic+"\n"+hy+"\nnot a key"
        val parsed=GeneralVpnRepository.parseBatch(body)
        assertEquals(3,parsed.profiles.size);assertEquals(1,parsed.skipped)
        assertTrue(hy in parsed.profiles);assertTrue(tuic in parsed.profiles)
        val json=org.json.JSONArray().put(link("x.example")).put(hy)
        assertEquals(2,GeneralVpnRepository.parse(json.toString()).size)
    }

    @Test fun removalCleanupOnlyRemovesIsolatedUnprotectedMembership() {
        val vault=Vault();val profiles=Catalogue()
        val shared=link("same.example");val alone=link("alone.example");val selected=link("selected.example")
        val repo=GeneralVpnRepository.forTest(profiles,vault){req->
            val body=if(req.url.endsWith("/a"))listOf(shared,alone,selected).joinToString("\n") else shared
            SafeHttp.Response(200,body.toByteArray())
        }
        repo.importProfiles("https://feed.example/a","A")
        repo.importProfiles("https://feed.example/b","B")
        val keep=profiles.all().single{it.endpoint=="selected.example:443"}.id
        val a=repo.sources().single{it.name=="A"}
        assertEquals(1,repo.removeWithCleanup(a.id,true,setOf(keep)){true})
        assertTrue(profiles.all().any{it.endpoint=="same.example:443"})
        assertTrue(profiles.all().any{it.endpoint=="selected.example:443"})
        assertTrue(profiles.all().any{it.id=="manual"})
        assertFalse(profiles.all().any{it.endpoint=="alone.example:443"})
    }

}
