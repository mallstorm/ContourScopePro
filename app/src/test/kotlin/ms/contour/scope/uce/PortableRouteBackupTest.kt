package ms.contour.scope.uce

import android.app.Application
import org.json.JSONArray
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class PortableRouteBackupTest {
    @Test fun remoteIdsAndRecordingNeverRestoreAsActiveRoutes() {
        val remote=AppRoute("org.test.one","Test",serverId=777,enabled=true,reserve=listOf(888),record=true,decrypt=true,
            sites=listOf("example.test"),siteServer=999,blockedByApp=mapOf("org.test.one" to listOf("ads.example.test")),knownAdsByApp=setOf("org.test.one"),adSessions=mapOf("org.test.one" to AppAdScope.newEpoch()))
        val direct=AppRoute("org.test.two","Second",serverId=AppRoutes.DIRECT,smartDns=AppSmartDns("provider",listOf("example.test")))
        val payload=JSONArray(AppRoutes.encode(PortableRouteCards.portable(listOf(remote,direct))))
        val restored=PortableRouteCards.validate(payload)
        val a=restored.first();assertEquals(0L,a.serverId);assertFalse(a.enabled);assertFalse(a.record);assertFalse(a.decrypt)
        assertEquals(emptyList<Long>(),a.reserve);assertEquals(0L,a.siteServer);assertEquals(listOf("example.test"),a.sites)
        assertEquals(listOf("ads.example.test"),a.manualAds("org.test.one"));assertTrue(a.adSessions.isEmpty())
        assertEquals(AppRoutes.DIRECT,restored.last().serverId);assertFalse(restored.last().enabled)
        assertEquals("provider",restored.last().smartDns?.providerId)
        payload.getJSONObject(0).put("server",777)
        assertThrows(IllegalArgumentException::class.java){PortableRouteCards.validate(payload)}
    }

    @Test fun mergeDoesNotOverwriteExistingOrSilentlySplitOverlappingGroup() {
        val existing=listOf(AppRoute("org.test.one","Original",serverId=12))
        val conflicting=AppRoute("org.test.one","Different",extra=listOf(AppRef("org.test.two","Two")))
        val new=AppRoute("org.test.three","Third")
        val merged=PortableRouteCards.merge(existing,listOf(conflicting,new))
        assertEquals(existing.first(),merged.first())
        assertEquals(listOf("org.test.one","org.test.three"),merged.flatMap{it.packages})
        assertFalse(merged.last().enabled);assertNotEquals("legacy",merged.last().adScope("org.test.three")?.epoch)
    }

    @Test fun nonSecretCatalogueRejectsEmbeddedCredentialsAndUntrustedExtraFields() {
        val raw=org.json.JSONObject("""{"profiles":[{"name":"vless://secret-uuid@private.test","type":"vless","endpoint":"user:password@private.test:443","key":"secret-uuid"}],"sources":[{"name":"token=secret-query","host":"https://private.test/token=secret-query","count":9,"url":"https://private.test/key?token=secret-query"}],"complete":true}""")
        val safe=ms.contour.scope.GeneralVpnBackup.validate(raw).toString()
        for(secret in listOf("secret-uuid","secret-query","password","vless://","https://"))assertFalse(safe.contains(secret))
        assertTrue(safe.contains("Профиль"));assertTrue(safe.contains("Подписка"))
    }

    @Test fun actualBackupRestoresNewCardDisabledAndPreservesExistingOne() {
        val app=org.robolectric.RuntimeEnvironment.getApplication()
        val engine=UceEngine.get(app);val before=AppRoutes.load(engine.db)
        try {
            val original=AppRoute("org.fixture.keep","Original",serverId=42)
            val toBackup=AppRoute("org.fixture.restored","Restored",serverId=777,record=true)
            AppRoutes.save(engine.db,listOf(original,toBackup))
            val backup=ms.contour.scope.BackupManager.createBackup(app)
            AppRoutes.save(engine.db,listOf(original))
            ms.contour.scope.BackupManager.restore(app,backup)
            val next=AppRoutes.load(engine.db)
            assertEquals(original,next.first())
            assertFalse(next.last().enabled);assertEquals(0L,next.last().serverId);assertFalse(next.last().record)
            assertEquals("org.fixture.restored",next.last().pkg)
        } finally { AppRoutes.save(engine.db,before) }
    }

}
