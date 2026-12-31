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
    private fun scope(pkg: String) = AppAdScope(pkg, "legacy")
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

    @Test fun domainsAreCountedPerPackageAndStayBounded() {
        AppDomains.clearAll()
        repeat(3) { AppDomains.record(scope("a"), "ads.example.com") }
        AppDomains.record(scope("b"), "other.example.com")
        AppDomains.record(null, "ignored.example.com")
        assertEquals(listOf("ads.example.com" to 3), AppDomains.snapshot(scope("a")).map { it.host to it.count })
        assertEquals(listOf("other.example.com" to 1), AppDomains.snapshot(scope("b")).map { it.host to it.count })
        repeat(900) { AppDomains.record(scope("c"), "h$it.example.com") }
        assertTrue(AppDomains.snapshot(scope("c")).size <= 300)
        AppDomains.clear(scope("a"))
        assertTrue(AppDomains.snapshot(scope("a")).isEmpty())
        assertEquals(1, AppDomains.snapshot(scope("b")).size)
    }

    @Test fun blockedHostsSurviveStorageAndStayClean() {
        val card = AppRoute("a", "A", 1).withBlocked("a", listOf("Ads.Example.com", "ads.example.com", "bad host", "10.0.0.1", "t.example.org"))
        assertEquals(setOf("ads.example.com", "t.example.org", "10.0.0.1"), card.manualAds("a").toSet())
        assertEquals(card.manualAds("a"), AppRoutes.decode(AppRoutes.encode(listOf(card))).single().manualAds("a"))
        assertEquals(emptyList<String>(), AppRoutes.decode("""[{"pkg":"a","label":"A","server":7}]""").single().manualAds("a"))
    }

    @Test fun sameCardNewGameHasNoOldRulesAndSplitKeepsItsOwnPolicy() {
        val water = AppRoute("water","Water Sort",AppRoutes.DIRECT,blocked = listOf("rt.applovin.com"))
        val together = AppRoutes.addApps(listOf(water), water.id, listOf(AppRef("slay","Slay"))).single()
        assertEquals(listOf("rt.applovin.com"), together.manualAds("water"))
        assertTrue(together.manualAds("slay").isEmpty())
        val edited = together.withBlocked("slay", listOf("ads.slay.example")).withKnownAds("slay", true)
        assertFalse("slay" in edited.knownAdsByApp && "water" in edited.knownAdsByApp)
        assertEquals(listOf("rt.applovin.com"), edited.effectiveAds("water"))
        assertTrue("applovin.com" in edited.effectiveAds("slay"))
        val loaded = AppRoutes.decode(AppRoutes.encode(listOf(edited))).single()
        assertEquals(edited,loaded)
        val split = AppRoutes.splitApp(listOf(loaded), loaded.id, "slay")
        assertEquals(listOf("rt.applovin.com"), split.first().manualAds("water"))
        assertEquals(listOf("ads.slay.example"), split.last().manualAds("slay"))
        assertTrue("slay" in split.last().knownAdsByApp)
        assertFalse("slay" in split.first().knownAdsByApp)
    }

    @Test fun ambiguousOldCardIsNotAttributedEvenAfterRemovingOneGame() {
        val old = AppRoutes.decode("""[{"pkg":"a","label":"A","server":-1,"apps":[{"pkg":"b","label":"B"}],"blocked":["ads.example.com"]}]""").single()
        assertTrue(old.legacyAdsAmbiguous)
        assertTrue(old.effectiveAds("a").isEmpty())
        assertTrue(old.effectiveAds("b").isEmpty())
        val single = AppRoutes.removeApp(listOf(old),old.id,"a").single()
        assertTrue(single.effectiveAds("b").isEmpty())
        assertFalse(single.legacyAdsAmbiguous)
        assertTrue(single.blocked.isEmpty())
        val assigned = old.assignLegacyAds("a")
        assertEquals(listOf("ads.example.com"), assigned.manualAds("a"))
        assertTrue(assigned.manualAds("b").isEmpty())
        assertTrue(assigned.blocked.isEmpty())
    }

    @Test fun multipleUidExitsDoNotHideFailingCardHealth() {
        val bad = CardHealth(1,false,"failed",100)
        val good = CardHealth(1,true,"good",200)
        assertEquals(false,AppAdUidPolicy.combineHealth(listOf(bad,good)).ok)
        assertEquals(false,AppAdUidPolicy.combineHealth(listOf(good,bad)).ok)
        assertNull(AppAdUidPolicy.combineHealth(listOf(good,CardHealth(1,null))).ok)
        assertEquals(200L,AppAdUidPolicy.combineHealth(listOf(bad,good)).checkedAt)
    }

    @Test fun exactUidOwnershipDoesNotGuessFromSelectedApps() {
        assertEquals("game.a", AppAdUidPolicy.uniquePackage(listOf("game.a"), listOf("game.a")))
        assertNull(AppAdUidPolicy.uniquePackage(listOf("game.a"), listOf("game.a","game.b")))
        assertNull(AppAdUidPolicy.uniquePackage(listOf("game.a","game.b"), listOf("game.a","game.b")))
        assertNull(AppAdUidPolicy.uniquePackage(listOf("game.a"), null))
        assertNull(AppAdUidPolicy.uniquePackage(listOf("game.a"), listOf("different")))
    }

    @Test fun differentUidRulesUnderSameDirectCardHaveNoCrossAppBlock() {
        val card = AppRoute("water","Water",AppRoutes.DIRECT, extra = listOf(AppRef("slay","Slay")))
            .withBlocked("water", listOf("ads.water.example")).withBlocked("slay", listOf("ads.slay.example","203.0.113.8"))
        val owners = linkedMapOf(10101 to card, 10102 to card)
        val groups = AppAdUidPolicy.groups(owners, mapOf(card.id to AppRoutes.DIRECT), mapOf(10101 to "water",10102 to "slay"))
        assertEquals(2,groups.size)
        val exits = groups.map { (key,members) ->
            AppRouteConfig.named(AppExit("direct", AppExit.directOutbound(), members.map{it.key}, blocked = key.third.blocked), "exit")
        }
        assertTrue(AppAdUidPolicy.groups(owners,mapOf(card.id to AppRoutes.DIRECT),emptyMap()).all{it.key.third.blocked.isEmpty()})
        assertNotEquals(exits[0].tag, exits[1].tag)
        val rules = JSONObject(AppRouteConfig.build(exits)).getJSONObject("routing").getJSONArray("rules")
        val scoped = (0 until rules.length()).map { rules.getJSONObject(it) }.filter { it.has("process") && (it.has("domain") || it.has("ip")) && it.optString("outboundTag")==AppRouteConfig.BLOCK }
        assertEquals(3,scoped.size)
        for (rule in scoped) {
            val uid = rule.getJSONArray("process").getString(0)
            assertEquals(1,rule.getJSONArray("process").length())
            if(rule.has("domain")) assertEquals(if(uid=="10101") "domain:ads.water.example" else "domain:ads.slay.example",rule.getJSONArray("domain").getString(0))
            if(rule.has("ip")) { assertEquals("10102",uid); assertEquals("203.0.113.8",rule.getJSONArray("ip").getString(0)) }
        }
    }

    private fun outgoing(payload: ByteArray, udp: Boolean, remotePort: Int): ByteArray {
        val header = if(udp) 28 else 40
        val p = ByteArray(header+payload.size)
        p[0]=0x45; p[9]=(if(udp) 17 else 6).toByte()
        p[2]=(p.size shr 8).toByte(); p[3]=p.size.toByte()
        byteArrayOf(10,10,16,1).copyInto(p,12); byteArrayOf(10,10,16,2).copyInto(p,16)
        p[20]=0x33; p[21]=0x44; p[22]=(remotePort shr 8).toByte(); p[23]=remotePort.toByte()
        if(udp){p[24]=((payload.size+8) shr 8).toByte();p[25]=(payload.size+8).toByte()} else p[32]=0x50
        payload.copyInto(p,header); return p
    }

    @Test fun dnsAndHttpEvidenceAreExactAndUnknownOwnerIsNotAttributed() {
        AppDomains.clearAll()
        val query = byteArrayOf(0,1,1,0,0,1,0,0,0,0,0,0,3,97,100,115,7,101,120,97,109,112,108,101,3,99,111,109,0,0,1,0,1)
        val dns = outgoing(query,true,53)
        val http = outgoing("GET /private/path HTTP/1.1\r\nHost: ads.other.example:80\r\nCookie: private\r\n\r\n".toByteArray(),false,80)
        AppAdPacketEvidence.observe(dns,dns.size){_,_,_,_,_->null}
        assertTrue(AppDomains.snapshot(scope("a")).isEmpty())
        AppAdPacketEvidence.observe(dns,dns.size){_,_,_,_,_->scope("a")}
        AppAdPacketEvidence.observe(http,http.size){_,_,_,_,_->scope("b")}
        assertEquals(listOf("ads.example.com"),AppDomains.snapshot(scope("a")).map{it.host})
        assertEquals(listOf("ads.other.example"),AppDomains.snapshot(scope("b")).map{it.host})
        val malformed = outgoing("GET / HTTP/1.1\r\nHost: a.example.com\r\nHost: b.example.com\r\n\r\n".toByteArray(),false,80)
        assertNull(AppAdPacketEvidence.extract(malformed,malformed.size))
        val response=dns.copyOf().also { it[30]=0x81.toByte() }; assertNull(AppAdPacketEvidence.extract(response,response.size))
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
        java.io.File(context.noBackupFilesDir, "app_domains_by_scope.json").delete()
        AppDomains.clearAll()
        AppDomains.attach(context)
        repeat(4) { AppDomains.record(scope("card1"), "ads.example.com") }
        AppDomains.record(scope("card1"), "other.example.org")
        AppDomains.flush()
        assertTrue(java.io.File(context.noBackupFilesDir, "app_domains_by_scope.json").isFile)
        // Перезапуск процесса: память пуста, список читается из файла.
        AppDomains.clearMemoryForTest()
        assertTrue(AppDomains.snapshot(scope("card1")).isEmpty())
        AppDomains.reloadForTest(context)
        assertEquals(listOf("ads.example.com" to 4, "other.example.org" to 1), AppDomains.snapshot(scope("card1")).map { it.host to it.count })
        AppDomains.clear(scope("card1"))
        AppDomains.flush()
        AppDomains.clearMemoryForTest(); AppDomains.reloadForTest(context)
        assertTrue(AppDomains.snapshot(scope("card1")).isEmpty())
    }

    @Test fun removeReaddAndResetHaveFreshJournalEvenWithOldTunnelCallbacks() {
        AppDomains.clearMemoryForTest()
        val context = androidx.test.core.app.ApplicationProvider.getApplicationContext<Application>()
        java.io.File(context.noBackupFilesDir, "app_domains_by_scope.json").delete()
        AppDomains.attach(context)
        val original = AppRoutes.newCards(emptyList(),listOf(AppRef("water","Water Sort"),AppRef("slay","Slay")),true).single()
            .withBlocked("water",listOf("ads.old.example")).withKnownAds("water",true)
            .withBlocked("slay",listOf("ads.friend.example"))
        val old = original.adScope("water")!!
        val other = original.adScope("slay")!!
        AppDomains.record(old,"ads.old.example")
        AppDomains.record(other,"ads.friend.example")
        val removed = AppRoutes.removeApp(listOf(original),original.id,"water")
        val readded = AppRoutes.addApps(removed,removed.single().id,listOf(AppRef("water","Water Sort"))).single()
        val fresh = readded.adScope("water")!!
        assertNotEquals(old,fresh)
        assertTrue(readded.manualAds("water").isEmpty())
        assertFalse("water" in readded.knownAdsByApp)
        assertTrue(AppDomains.snapshot(fresh).isEmpty())
        assertEquals(other,readded.adScope("slay"))
        AppDomains.retire(AppRoutes.removedAdScopes(listOf(original),listOf(readded)))
        repeat(50) { AppDomains.record(old,"late.example") }
        AppDomains.record(fresh,"new.example")
        assertTrue(AppDomains.snapshot(old).isEmpty())
        assertEquals(listOf("new.example"),AppDomains.snapshot(fresh).map{it.host})
        assertEquals(listOf("ads.friend.example"),AppDomains.snapshot(other).map{it.host})
        val reset = readded.withBlocked("water",listOf("new.example")).withKnownAds("water",true).resetAds("water")
        assertNotEquals(fresh,reset.adScope("water"))
        assertTrue(reset.effectiveAds("water").isEmpty())
        assertEquals(readded.manualAds("slay"),reset.manualAds("slay"))
        assertEquals(reset,AppRoutes.decode(AppRoutes.encode(listOf(reset))).single())
        AppDomains.retire(AppRoutes.removedAdScopes(listOf(readded),listOf(reset)))
        AppDomains.flush()
        AppDomains.clearMemoryForTest(); AppDomains.reloadForTest(context)
        assertTrue(AppDomains.snapshot(old).isEmpty())
        assertTrue(AppDomains.snapshot(fresh).isEmpty())
        assertTrue(AppDomains.snapshot(reset.adScope("water")).isEmpty())
        assertEquals(listOf("ads.friend.example"),AppDomains.snapshot(other).map{it.host})
        AppDomains.clearAll(); AppDomains.flush(); AppDomains.clearMemoryForTest()
    }

    @Test fun splitKeepsMembershipTokenRatherThanErasingAnotherGame() {
        val card = AppRoutes.newCards(emptyList(),listOf(AppRef("water","Water"),AppRef("slay","Slay")),true).single()
        val split = AppRoutes.splitApp(listOf(card),card.id,"slay")
        assertEquals(card.adScope("water"),split.first().adScope("water"))
        assertEquals(card.adScope("slay"),split.last().adScope("slay"))
        assertTrue(AppRoutes.removedAdScopes(listOf(card),split).isEmpty())
    }

    @Test fun largeMenuProjectsOnlyOnceAndHasExactSuffixCoverage() {
        val current = scope("water")
        val rules = (0 until 100).map{"ad$it.example.com"} + "203.0.113.1"
        val seen = (0 until 300).map{AppDomains.Seen("sub.ad$it.example.com",it+1,0)} +
            (0 until 120).map{AppDomains.Seen("203.0.113.$it",1,0)}
        val begin = System.nanoTime()
        val view = AppAdMenuProjection.build(current,rules,seen)
        assertEquals(420,view.observed); assertEquals(101,view.matching)
        assertEquals(319,view.selectable.size); assertEquals(119,view.addresses.size)
        assertFalse("sub.ad9.example.com" in view.selectable)
        assertTrue("sub.ad109.example.com" in view.selectable)
        val ipOnly = AppAdMenuProjection.build(current,listOf("203.0.113.1"),listOf(AppDomains.Seen("name.203.0.113.1",1,0)))
        assertEquals(0,ipOnly.matching)
        var picked = emptySet<String>()
        repeat(500){val host = "sub.ad${100+it%200}.example.com"; if(host in view.selectable) picked = if (host in picked) picked-host else picked+host}
        assertTrue(picked.all { it in view.selectable })
        println("420 observations, 101 rules, 500 selections: ${(System.nanoTime()-begin)/1_000_000} ms on JVM fixture")
    }

    @Test fun trafficCountsAreBatchedAndDoNotRepublishPerConnection() {
        val batch = AppRouteTrafficBatch()
        val before = AppRoutesState()
        repeat(30_000){batch.record(listOf("water"))}; repeat(400){batch.record(listOf("slay"))}
        batch.record(null)
        assertEquals(emptyMap<String,AppTraffic>(),before.traffic)
        val one = batch.drain().merge(before,setOf("water","slay"),mapOf("water" to (20L to 40L)),null)
        assertEquals(AppTraffic(30_000,20,40),one.traffic["water"])
        assertEquals(400,one.traffic["slay"]?.connections)
        assertEquals(1,one.unknown)
        assertEquals(one,batch.drain().merge(one,setOf("water","slay"),emptyMap(),null))
    }

    @Test fun routeWriteQueuePersistsLatestDraftInOrder() = kotlinx.coroutines.runBlocking {
        val context = androidx.test.core.app.ApplicationProvider.getApplicationContext<Application>()
        val db = UceDatabase(context,AesCipher(ByteArray(32)),null)
        try {
            val first = AppRoute("water","Water Sort",AppRoutes.DIRECT).withKnownAds("water",true)
            val second = first.resetAds("water")
            val a = AppRouteSaveQueue.submit(db,listOf(first))
            val b = AppRouteSaveQueue.submit(db,listOf(second))
            kotlinx.coroutines.withTimeout(20_000) { a.result.await().getOrThrow(); b.result.await().getOrThrow() }
            assertEquals(listOf(second),AppRoutes.load(db))
            assertTrue(AppRoutes.load(db).single().effectiveAds("water").isEmpty())
        } finally { db.close() }
    }

}
