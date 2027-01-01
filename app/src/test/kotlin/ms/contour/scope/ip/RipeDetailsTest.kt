package ms.contour.scope.ip

import android.app.Application
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.util.concurrent.atomic.AtomicInteger

/** Sanitized live public RIPE responses from 2027-01-01, not simulated claims about access ISPs. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class RipeDetailsTest {
    private fun fixture(name: String) = JSONObject(requireNotNull(javaClass.getResourceAsStream("/ripe/$name.json")).bufferedReader().use { it.readText() })
    private val prefix = "2001:678:724::/48"
    private val asn = "AS202383"
    private fun endpoint(name: String, resource: String) = when(name) {
        "as-overview" -> fixture("asn-overview")
        "prefix-overview" -> fixture("prefix-overview")
        "whois" -> fixture(if (resource.startsWith("AS")) "whois-asn" else "whois-prefix")
        "announced-prefixes" -> fixture("prefixes")
        else -> error("unexpected endpoint")
    }
    @Test fun actualExampleSeparatesAllocationFromBgpOrigin() = runBlocking {
        val calls = AtomicInteger()
        val repo = RipeDetailsRepository({ n, q -> calls.incrementAndGet(); endpoint(n, q) },
            { id -> calls.incrementAndGet(); assertEquals("ORG-AKTE1-RIPE", id); fixture("org-prefix") }, { 1000L })
        val r = repo.load(prefix)
        assertEquals(asn, r.routing!!.origins.single().asn)
        assertTrue(r.routing.origins.single().holder.contains("EL.K.STIL"))
        assertEquals("2027-01-01T08:00:00", r.routing.measuredAt)
        assertEquals("ORG-AKTE1-RIPE", r.registration!!.orgHandle)
        assertTrue(r.registration.orgName.contains("EXPRESS CREDIT"))
        assertTrue(r.registration.organizationAddress.contains("Lugansk"))
        assertTrue(localRipeAgreement(asn, r.routing).contains("присутствует"))
        assertTrue(localRipeAgreement("AS42", r.routing).contains("отличается"))
        assertEquals(3, calls.get())
        assertEquals(r, repo.load(prefix))
        assertEquals(3, calls.get())
        repo.load(prefix, refresh = true)
        assertEquals(6, calls.get())
    }
    @Test fun actualAsnAndCurrentAnnouncementsAreDistinctFromHistoricalPrefixes() = runBlocking {
        val repo = RipeDetailsRepository(::endpoint, { id -> assertEquals("ORG-EL312-RIPE", id); fixture("org-asn") })
        val r = repo.load(asn)
        assertTrue(r.routing!!.announced)
        assertEquals("EL.K.STIL LLC", r.registration!!.orgName)
        assertTrue(r.registration.organizationAddress.contains("Kiev"))
        assertEquals(0, r.prefixes!!.ipv4)
        assertEquals(2, r.prefixes.ipv6)
        assertTrue(prefix in r.prefixes.prefixes)
        val d = RipeDetailsParser.data(fixture("prefixes"))
        d.getJSONArray("prefixes").getJSONObject(0).getJSONArray("timelines").getJSONObject(0)
            .put("endtime","2026-12-20T08:00:00")
        assertEquals(listOf(prefix), RipeDetailsParser.prefixes(asn,d).prefixes)
    }
    @Test fun nameAndInverseSearchUseActualRegistryRelation() {
        val result = RipeDetailsParser.search(fixture("search")).single()
        assertEquals("ORG-EL312-RIPE", result.orgHandle)
        assertEquals("", result.asn)
        assertEquals(asn, RipeDetailsParser.search(fixture("inverse"), result.orgHandle).single().asn)
        assertTrue(RipeDetailsParser.search(fixture("inverse"), "ORG-OTHER-RIPE").isEmpty())
    }
    @Test fun malformedMismatchedAndCoveringResponsesAreNotFalseConfirmation() {
        assertNull(RipeResource.normalize("https://example.com/24"))
        assertNull(RipeResource.normalize("AS4294967296"))
        assertNull(RipeResource.normalize("2001:db8::/129"))
        val d = RipeDetailsParser.data(fixture("prefix-overview"))
        assertThrows(IllegalArgumentException::class.java) { RipeDetailsParser.routing("2001:db8::/48", d) }
        d.put("is_less_specific", true)
        assertTrue(RipeDetailsParser.routing("2001:678:724:1::/64", d).covering)
        d.put("announced",false)
        assertTrue(localRipeAgreement(asn, RipeDetailsParser.routing("2001:678:724:1::/64", d)).contains("не подтверждена"))
    }
    @Test fun networkFailureRetainsIndependentRegistrySectionAndDoesNotCacheIncompleteResults() = runBlocking {
        val calls = AtomicInteger()
        val repo = RipeDetailsRepository({ name, resource ->
            if(name == "prefix-overview") { calls.incrementAndGet(); error("offline") }
            endpoint(name, resource)
        }, { fixture("org-prefix") })
        val r = repo.load(prefix)
        assertNull(r.routing); assertNotNull(r.registration); assertTrue(r.problems.isNotEmpty())
        repo.load(prefix)
        assertEquals(2, calls.get())
    }
}
