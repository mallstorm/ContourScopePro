package ms.contour.scope.uce

import android.app.Application
import android.os.SystemClock
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class AppAdQuickEvidenceTest {
    private val water = AppAdScope("water", "legacy")
    private val other = AppAdScope("slay", "legacy")

    @Test fun freshKnownHostsOnlyNeverGuessIpTrackersOrSameService() {
        val session = AppAdQuickEvidence.arm(water, 1000)
        try {
            listOf("ev.adriver.ru", "ad.eu.doubleclick.net", "mc.yandex.ru", "report.appmetrica.yandex.net",
                "ads.rutube.ru", "video.rutube.ru", "cdn.example.org", "8.8.8.8", "2001:db8::1").forEach {
                AppAdQuickEvidence.observe(water, it, 2000)
            }
            AppAdQuickEvidence.observe(other, "abc.adfox.ru", 2999)
            AppAdQuickEvidence.observe(AppAdScope("water", AppAdScope.newEpoch()), "xyz.adfox.ru", 2999)
            AppAdQuickEvidence.observe(water, "old.adfox.ru", 999)
            assertEquals(setOf("ev.adriver.ru","ad.eu.doubleclick.net"), AppAdQuickEvidence.candidates(session,emptyList(),100,3000).toSet())
            assertEquals(listOf("ev.adriver.ru"), AppAdQuickEvidence.candidates(session,listOf("doubleclick.net"),100,3000))
            assertTrue(AppAdQuickEvidence.candidates(session,emptyList(),100,32001).isEmpty())
            assertFalse(AppAdQuickEvidence.isCurrent(session,181000))
        } finally { AppAdQuickEvidence.close(session) }
    }

    @Test fun realJournalPathIncludesOnlyArmedScopeAndDoesNotReuseOldRecords() {
        AppDomains.clearMemoryForTest()
        AppDomains.record(water, "past.adfox.ru")
        val session = AppAdQuickEvidence.arm(water)
        try {
            AppDomains.record(water, "ev.adriver.ru")
            AppDomains.record(other, "other.adfox.ru")
            AppDomains.record(water, "mc.yandex.ru")
            assertEquals(listOf("ev.adriver.ru"), AppAdQuickEvidence.candidates(session,emptyList(),100,SystemClock.elapsedRealtime()))
            val next = AppAdQuickEvidence.arm(other)
            try {
                assertTrue(AppAdQuickEvidence.candidates(session,emptyList(),100).isEmpty())
                AppAdQuickEvidence.close(session)
                AppDomains.record(other,"new.adfox.ru")
                assertEquals(listOf("new.adfox.ru"), AppAdQuickEvidence.candidates(next,emptyList(),100))
            } finally { AppAdQuickEvidence.close(next) }
        } finally { AppAdQuickEvidence.close(session); AppDomains.clearMemoryForTest() }
    }

    @Test fun exactPackageRulesOnlyAndResetRetiresSelection() {
        val first = AppRoute("water","Water Sort",AppRoutes.DIRECT,extra=listOf(AppRef("slay","Slay")))
            .withManualAds("slay",listOf("slay.adfox.ru"))
        val original = listOf(first)
        val changed = AppAdQuickEvidence.add(original,first.id,water,listOf("ev.adriver.ru","ads.rutube.ru","mc.yandex.ru","8.8.8.8"))!!
        val card = changed.single()
        assertEquals(listOf("ev.adriver.ru"),card.manualAds("water"))
        assertEquals(listOf("slay.adfox.ru"),card.manualAds("slay"))
        assertTrue(card.knownAdsByApp.isEmpty())
        assertNull(AppAdQuickEvidence.add(changed,card.id,water,listOf("ev.adriver.ru")))
        assertNull(AppAdQuickEvidence.add(listOf(card.resetAds("water")),card.id,water,listOf("ev.adriver.ru")))
        assertNull(AppAdQuickEvidence.add(original,first.id,water,listOf("video.rutube.ru")))
        val full = first.withManualAds("water",(1..AppRoutes.MAX_SITES).map { "node$it.example.org" })
        assertNull(AppAdQuickEvidence.add(listOf(full),full.id,water,listOf("ev.adriver.ru")))
    }

    @Test fun liveWriterDoesNotOverwriteExternalRulesOrSaveAfterRevocation() = runBlocking {
        val context = ApplicationProvider.getApplicationContext<Application>()
        val db = UceDatabase(context,AesCipher(ByteArray(32)),null)
        try {
            val initial = listOf(AppRoute("water","Water Sort",AppRoutes.DIRECT))
            AppRoutes.save(db,initial)
            val next = AppAdQuickEvidence.add(initial,"water",water,listOf("ev.adriver.ru"))!!
            val revoked = AppRouteSaveQueue.submitQuick(db,initial,next){ false }!!
            assertTrue(withTimeout(20000){revoked.result.await()}.isFailure)
            assertEquals(initial,AppRoutes.load(db))
            val revision = AppRouteSaveQueue.externalRevision.value
            val write = AppRouteSaveQueue.submitQuick(db,initial,next){ true }!!
            assertEquals(next,withTimeout(20000){write.result.await().getOrThrow()})
            assertEquals(revision+1,AppRouteSaveQueue.externalRevision.value)
            val stale = AppRouteSaveQueue.submit(db,listOf(initial.single().copy(label="stale")),initial)
            assertTrue(withTimeout(20000){stale.result.await()}.exceptionOrNull() is AppRouteSaveQueue.Conflict)
            assertEquals(next,AppRoutes.load(db))
            val fresh = AppRouteSaveQueue.submit(db,listOf(next.single().copy(label="current")),next)
            assertEquals("current",withTimeout(20000){fresh.result.await().getOrThrow()}.single().label)
            assertEquals(listOf("ev.adriver.ru"),AppRoutes.load(db).single().manualAds("water"))
        } finally { db.close() }
    }
    @Test fun independentAdAndVideoSamplesNeverPromoteUnknownAndExcludeSharedOrigin() {
        val session = AppAdQuickEvidence.arm(water, 1000)
        try {
            // Ad sample has an unknown endpoint, a known ad network, a shared video host, tracker and unverified IP.
            listOf("separate.example.net","media.rutube.ru","ev.adriver.ru","mc.yandex.ru","8.8.8.8")
                .forEach { AppAdQuickEvidence.observe(water,it,5000) }
            AppAdQuickEvidence.observe(other,"other.example.net",5000)
            assertTrue(AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.AD,7000).accepted)
            assertFalse(AppAdQuickEvidence.comparison(session,7000).comparable)
            assertTrue(AppAdQuickEvidence.comparison(session,7000).candidates.isEmpty())
            assertFalse(AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.VIDEO,8000).accepted)
            // Video mark cannot reuse the first window. Shared media names are excluded.
            listOf("media.rutube.ru","ordinary.example.net","8.8.4.4")
                .forEach { AppAdQuickEvidence.observe(water,it,13000) }
            val comparison = AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.VIDEO,15000).comparison
            assertTrue(comparison.comparable)
            assertEquals(1,comparison.shared)
            assertEquals(1,comparison.adIps)
            assertEquals(1,comparison.videoIps)
            assertEquals(listOf(AppAdQuickEvidence.Candidate("separate.example.net",1)),comparison.candidates)
            val card = AppRoute("water","RUTUBE",AppRoutes.DIRECT)
            assertNull(AppAdQuickEvidence.add(listOf(card),card.id,water,comparison.candidates.map { it.host }))
            assertEquals(listOf("ev.adriver.ru"),AppAdQuickEvidence.candidates(session,emptyList(),100,15000))
            // A future ordinary observation excludes an earlier ad-only candidate.
            AppAdQuickEvidence.observe(water,"separate.example.net",21000)
            assertTrue(AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.VIDEO,24000).comparison.candidates.isEmpty())
        } finally { AppAdQuickEvidence.close(session) }
    }

    @Test fun noNameEvidenceDoesNotInventCandidateAndResetClosesSampleScope() {
        val session = AppAdQuickEvidence.arm(water,1000)
        try {
            AppAdQuickEvidence.observe(water,"unknown.example.org",5000)
            AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.AD,7000)
            AppAdQuickEvidence.observe(water,"1.1.1.1",11000)
            val c = AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.VIDEO,13000).comparison
            assertFalse(c.comparable); assertTrue(c.candidates.isEmpty()); assertEquals(1,c.videoIps)
            val next = AppAdQuickEvidence.arm(AppAdScope("water",AppAdScope.newEpoch()),14000)
            try {
                assertFalse(AppAdQuickEvidence.comparison(session,15000).comparable)
                assertEquals(0,AppAdQuickEvidence.comparison(next,15000).ads)
                assertFalse(AppAdQuickEvidence.mark(session,AppAdQuickEvidence.Playback.AD,17000).accepted)
            } finally { AppAdQuickEvidence.close(next) }
        } finally { AppAdQuickEvidence.close(session) }
    }
}
