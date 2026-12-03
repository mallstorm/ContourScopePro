package ms.contour.scope.uce

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import android.app.Application

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class AdDomainsTest {
    @Test fun knownAdAndTrackerHostsAreRecognised() {
        assertEquals(AdDomains.Kind.AD, AdDomains.classify("googleads.g.doubleclick.net"))
        assertEquals(AdDomains.Kind.AD, AdDomains.classify("pagead2.googlesyndication.com"))
        assertEquals(AdDomains.Kind.TRACK, AdDomains.classify("www.google-analytics.com"))
        assertEquals(AdDomains.Kind.AD, AdDomains.classify("ads-eu.example.org"))
        assertEquals(AdDomains.Kind.TRACK, AdDomains.classify("telemetry.example.org"))
    }

    @Test fun servicesTheAppNeedsAreNeverOffered() {
        for (host in listOf("rr1---sn-abc.googlevideo.com", "i.ytimg.com", "www.youtube.com", "api.openai.com", "web.whatsapp.com")) {
            assertNull(host, AdDomains.classify(host))
            assertTrue(host, AdDomains.essential(host))
        }
        assertFalse(AdDomains.essential("googleads.g.doubleclick.net"))
    }

    @Test fun ordinaryWordsAreNotMistakenForAds() {
        for (host in listOf("loads.example.org", "heads.example.org", "downloads.example.com", "shadows.example.net", "static.example.com"))
            assertNull(host, AdDomains.classify(host))
    }

    @Test fun hostNamesAreCheckedBeforeStoring() {
        assertEquals("a.example.com", AdDomains.normalize(" A.Example.COM. "))
        assertNull(AdDomains.normalize("192.168.0.1"))
        assertNull(AdDomains.normalize("::1"))
        assertNull(AdDomains.normalize("bad host.com"))
        assertNull(AdDomains.normalize("x"))
    }

    @Test fun domainsAreCountedPerCardAndStayBounded() {
        AppDomains.clearAll()
        repeat(3) { AppDomains.record(listOf("a"), "ads.example.com") }
        AppDomains.record(listOf("a", "b"), "other.example.com")
        AppDomains.record(null, "ignored.example.com")
        assertEquals(listOf("ads.example.com" to 3, "other.example.com" to 1), AppDomains.snapshot("a").map { it.host to it.count })
        assertEquals(1, AppDomains.snapshot("b").size)
        repeat(900) { AppDomains.record(listOf("c"), "h$it.example.com") }
        assertTrue(AppDomains.snapshot("c").size <= 300)
    }

    @Test fun blockedHostsSurviveStorageAndStayClean() {
        val card = AppRoute("a", "A", 1).withBlocked(listOf("Ads.Example.com", "ads.example.com", "bad host", "10.0.0.1", "t.example.org"))
        assertEquals(listOf("ads.example.com", "t.example.org"), card.blocked)
        assertEquals(card.blocked, AppRoutes.decode(AppRoutes.encode(listOf(card))).single().blocked)
        assertEquals(emptyList<String>(), AppRoutes.decode("""[{"pkg":"a","label":"A","server":7}]""").single().blocked)
    }

    @Test fun blockedHostsBecomeBlackholeRuleBeforeTheAppRule() {
        val exit = AppExit("app-exit-0", JSONObject().put("protocol", "freedom"), listOf(10101), blocked = listOf("ads.example.com"))
        val rules = JSONObject(AppRouteConfig.build(listOf(exit))).getJSONObject("routing").getJSONArray("rules")
        var blockAt = -1; var appAt = -1
        for (i in 0 until rules.length()) {
            val r = rules.getJSONObject(i)
            if (r.optJSONArray("process") == null) continue
            if (r.has("domain")) { blockAt = i; assertEquals(AppRouteConfig.BLOCK, r.getString("outboundTag")); assertEquals("domain:ads.example.com", r.getJSONArray("domain").getString(0)) }
            else if (appAt < 0) appAt = i
        }
        assertTrue(blockAt in 0 until appAt)
    }

    @Test fun exitsWithDifferentBlockListsAreNotMerged() {
        val a = AppRouteConfig.named(AppExit("x", JSONObject().put("protocol", "freedom"), listOf(1), blocked = listOf("a.example.com")), "exit")
        val b = AppRouteConfig.named(AppExit("x", JSONObject().put("protocol", "freedom"), listOf(1)), "exit")
        assertNotEquals(a.tag, b.tag)
    }

    @Test fun xrayServerNameIsPinnedToTheCheckedAddressButKeptForTlsAndHost() {
        val ws = JSONObject("""{"protocol":"vmess","settings":{"vnext":[{"address":"Srv.Example.com","port":443}]},"streamSettings":{"network":"ws","security":"tls","wsSettings":{"path":"/x"}}}""")
        AppRouteConfig.pinAddress(ws, "srv.example.com", "203.0.113.5")
        assertEquals("203.0.113.5", ws.getJSONObject("settings").getJSONArray("vnext").getJSONObject(0).getString("address"))
        assertEquals("srv.example.com", ws.getJSONObject("streamSettings").getJSONObject("tlsSettings").getString("serverName"))
        assertEquals("srv.example.com", ws.getJSONObject("streamSettings").getJSONObject("wsSettings").getString("host"))
        val grpc = JSONObject("""{"protocol":"vless","settings":{"vnext":[{"address":"srv.example.com","port":443}]},"streamSettings":{"network":"grpc","security":"reality","realitySettings":{"serverName":"front.example.org"},"grpcSettings":{"serviceName":"s"}}}""")
        AppRouteConfig.pinAddress(grpc, "srv.example.com", "203.0.113.5")
        assertEquals("front.example.org", grpc.getJSONObject("streamSettings").getJSONObject("realitySettings").getString("serverName"))
        assertFalse(grpc.getJSONObject("streamSettings").getJSONObject("grpcSettings").has("authority"))
        val grpcTls = JSONObject("""{"protocol":"vless","settings":{"vnext":[{"address":"srv.example.com","port":443}]},"streamSettings":{"network":"grpc","security":"tls","grpcSettings":{"serviceName":"s"}}}""")
        AppRouteConfig.pinAddress(grpcTls, "srv.example.com", "203.0.113.5")
        assertEquals("srv.example.com", grpcTls.getJSONObject("streamSettings").getJSONObject("grpcSettings").getString("authority"))
        val other = JSONObject("""{"protocol":"vless","settings":{"vnext":[{"address":"elsewhere.example.com","port":443}]}}""")
        AppRouteConfig.pinAddress(other, "srv.example.com", "203.0.113.5")
        assertEquals("elsewhere.example.com", other.getJSONObject("settings").getJSONArray("vnext").getJSONObject(0).getString("address"))
    }

    @Test fun seenHostsSurviveRestartAndAreKeptOutOfBackups() {
        val context = androidx.test.core.app.ApplicationProvider.getApplicationContext<Application>()
        java.io.File(context.noBackupFilesDir, "app_domains.json").delete()
        AppDomains.clearAll()
        AppDomains.attach(context)
        repeat(4) { AppDomains.record(listOf("card1"), "ads.example.com") }
        AppDomains.record(listOf("card1"), "other.example.org")
        AppDomains.flush()
        assertTrue(java.io.File(context.noBackupFilesDir, "app_domains.json").isFile)
        // Перезапуск процесса: память пуста, список читается из файла.
        AppDomains.clearMemoryForTest()
        assertTrue(AppDomains.snapshot("card1").isEmpty())
        AppDomains.reloadForTest(context)
        assertEquals(listOf("ads.example.com" to 4, "other.example.org" to 1), AppDomains.snapshot("card1").map { it.host to it.count })
        AppDomains.clear("card1")
        AppDomains.clearMemoryForTest(); AppDomains.reloadForTest(context)
        assertTrue(AppDomains.snapshot("card1").isEmpty())
    }
}
