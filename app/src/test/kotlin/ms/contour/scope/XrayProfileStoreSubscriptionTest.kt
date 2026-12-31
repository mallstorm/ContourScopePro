package ms.contour.scope

import android.app.Application
import android.content.Context
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/** Real SharedPreferences and Xray parser/store; only AndroidKeyStore boundary substituted on JVM. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class XrayProfileStoreSubscriptionTest {
    private class TestSecrets : XrayProfileStore.SecretAccess {
        private val map = ConcurrentHashMap<String,String>()
        override fun get(key: String): String = map[key].orEmpty()
        override fun put(key: String, value: String) { map[key] = value }
        override fun clear(key: String) { map.remove(key) }
    }
    private val context = ApplicationProvider.getApplicationContext<Application>()
    private fun clean() {
        context.getSharedPreferences("contour_xray_profiles_v2",Context.MODE_PRIVATE).edit().clear().commit()
        context.getSharedPreferences("contour_xray_profile_meta_v1",Context.MODE_PRIVATE).edit().clear().commit()
    }
    private val uuid = "11111111-1111-4111-8111-111111111111"
    private fun link(host: String, name: String) = "vless://$uuid@$host:443?type=tcp&security=tls#$name"

    @Test fun realProfileStoreDeduplicatesImportedProfilesAcrossInstancesAndPreservesSelection() {
        clean()
        val secrets = TestSecrets()
        val manualStore = XrayProfileStore(context,secrets)
        val sourceStore = XrayProfileStore(context,secrets)
        try {
            val manual = manualStore.add(link("manual.example","Manual"))
            val existing = booleanArrayOf(true)
            assertEquals(manual.id,sourceStore.importFromCatalogue(link("manual.example","FromSubscription"),existing).id)
            assertFalse(existing[0])
            val created = booleanArrayOf(false)
            val node = sourceStore.importFromCatalogue(link("source.example","Subscription"),created)
            assertTrue(created[0])
            assertEquals(manual.id,manualStore.info().id)
            manualStore.rename(node.id,"My renamed node")
            val second = XrayProfileStore(context,secrets)
            assertEquals(node.id,second.importFromCatalogue(link("source.example","NewLabel"),created).id)
            assertFalse(created[0]); assertEquals("My renamed node",second.info(node.id).name)
            assertEquals(link("source.example","Subscription"),second.raw(node.id))
            assertEquals(manual.id,second.info().id)
            val metadata = context.getSharedPreferences("contour_xray_profiles_v2",Context.MODE_PRIVATE).all.toString()
            assertFalse("Raw UUID must never be in plaintext profile metadata",metadata.contains(uuid))
            assertEquals(2,second.profiles().size)
        } finally { manualStore.clearAll(); clean() }
    }

    @Test fun concurrentCatalogueImportsAreSingleIdentityAcrossStoreInstances() {
        clean()
        val secrets = TestSecrets()
        val first = XrayProfileStore(context,secrets)
        val second = XrayProfileStore(context,secrets)
        val selected = first.add(link("selected.example","Manual"))
        val pool = Executors.newFixedThreadPool(4)
        val gate = CountDownLatch(1)
        try {
            val tasks = (0 until 12).map { n ->
                pool.submit<Pair<String,Boolean>> {
                    gate.await()
                    val result = booleanArrayOf(false)
                    val store = if (n % 2 == 0) first else second
                    store.importFromCatalogue(link("same.example","Sub$n"),result).id to result[0]
                }
            }
            gate.countDown()
            val results = tasks.map { it.get(15,TimeUnit.SECONDS) }
            assertEquals(1,results.map { it.first }.toSet().size)
            assertEquals(1,results.count { it.second })
            assertEquals(2,first.profiles().size)
            assertEquals(selected.id,second.info().id)
        } finally { gate.countDown(); pool.shutdownNow(); first.clearAll(); clean() }
    }

    @Test fun fullJsonHashCharactersAreNotTreatedAsUriLabel() {
        clean()
        val store = XrayProfileStore(context,TestSecrets())
        try {
            fun json(tag:String) = """{"outbounds":[{"protocol":"vless","tag":"proxy#$tag","settings":{"vnext":[{"address":"node.example","port":443,"users":[{"id":"$uuid","encryption":"none"}]}]}}]}"""
            val created = booleanArrayOf(false)
            val a = store.importFromCatalogue(json("first"),created); assertTrue(created[0])
            val b = store.importFromCatalogue(json("second"),created); assertTrue(created[0])
            assertNotEquals(a.id,b.id); assertEquals(a.id,store.info().id)
            assertEquals(a.id,store.importFromCatalogue(json("first"),created).id); assertFalse(created[0])
        } finally { store.clearAll(); clean() }
    }

    @Test fun oldPersistedSentinelIsNeverSelectedConnectedOrDeduplicatedAsCorrectedProfile() {
        clean()
        val secrets=TestSecrets()
        val store=XrayProfileStore(context,secrets)
        val bad="vless://$uuid@0.com:288?security=reality&type=grpc#ОШИБКА_ИМПОРТА_КЛЮЧА"
        val good=bad.substringBefore('#')+"#Europe"
        try {
            val manual=store.add(link("manual.example","Manual"))
            val old=store.importFromCatalogue(good,booleanArrayOf(false))
            // Reproduce a previously accepted diagnostic entry without bypassing the new public import guard.
            secrets.put("xray.profile.raw.v2."+old.id,bad)
            assertTrue(store.isErrorPlaceholder(old.id))
            store.rename(old.id,"Renamed")
            assertTrue(store.isErrorPlaceholder(old.id))
            assertThrows(IllegalArgumentException::class.java){store.select(old.id)}
            assertThrows(IllegalArgumentException::class.java){store.rawForConnection(old.id)}
            assertThrows(IllegalArgumentException::class.java){store.add(bad)}
            assertThrows(IllegalArgumentException::class.java){store.importFromCatalogue(bad,booleanArrayOf(false))}
            assertThrows(IllegalArgumentException::class.java){store.replace(manual.id,bad)}
            val created=booleanArrayOf(false)
            val corrected=store.importFromCatalogue(good,created)
            assertTrue(created[0]);assertNotEquals(old.id,corrected.id)
            assertEquals(manual.id,store.info().id)
            assertEquals(3,store.profiles().size)
            assertEquals(good,store.rawForConnection(corrected.id))
            store.delete(old.id);assertEquals(2,store.profiles().size)
        } finally { store.clearAll(); clean() }
    }
}
