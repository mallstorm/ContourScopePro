package ms.contour.scope.uce

import android.app.Application
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.net.InetAddress

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class UceAppRoutesTest {
    private fun server(link: String) = LinkParser.parse(link, "t", true)!!
    private val ip = InetAddress.getByAddress(byteArrayOf(11, 2, 3, 4))

    private fun twoExits() = listOf(
        AppExit("app-exit-0", AppRouteConfig.outbound(server("socks5://u:p@proxy.example.com:1080"), ip), listOf(10101)),
        AppExit("app-exit-1", AppRouteConfig.outbound(server("vless://11111111-2222-3333-4444-555555555555@vpn.example.com:443?security=tls&sni=vpn.example.com&type=tcp"), null), listOf(10202, 10303)))

    private fun rules(json: String) = JSONObject(json).getJSONObject("routing").getJSONArray("rules").let { a -> (0 until a.length()).map { a.getJSONObject(it) } }

    @Test fun eachAppGoesToItsOwnExitAndTheRestIsBlocked() {
        val rules = rules(AppRouteConfig.build(twoExits()))
        val byUid = rules.filter { it.has("process") }.associate { r -> r.getJSONArray("process").toString() to r.getString("outboundTag") }
        assertEquals(mapOf("[\"10101\"]" to "app-exit-0", "[\"10202\",\"10303\"]" to "app-exit-1"), byUid)
        assertEquals(AppRouteConfig.DNS_OUT, rules.first().getString("outboundTag"))
        val last = rules.last()
        assertEquals(AppRouteConfig.BLOCK, last.getString("outboundTag"))
        assertFalse(last.has("process"))
        assertFalse(last.has("inboundTag"))
    }

    @Test fun dnsUsesDohThroughTheExits() {
        val json = AppRouteConfig.build(twoExits())
        val root = JSONObject(json)
        val dns = root.getJSONObject("dns").getJSONArray("servers")
        for (i in 0 until dns.length()) {
            val entry = dns.getJSONObject(i)
            assertTrue(entry.getString("address").startsWith("https://"))
            assertTrue(rules(json).any { it.inboundTag() == entry.getString("tag") && it.getString("outboundTag").startsWith("app-dns-via-") })
        }
        val inbound = root.getJSONArray("inbounds").getJSONObject(0)
        assertEquals("tun", inbound.getString("protocol"))
        assertTrue("ядро не перезапускается, поэтому имя сайта читается всегда и только для выбора пути",
            inbound.getJSONObject("sniffing").getBoolean("routeOnly"))
        assertEquals("AsIs", root.getJSONObject("routing").getString("domainStrategy"))
    }

    @Test fun quicIsBlockedBeforeAppRules() {
        val rules = rules(AppRouteConfig.build(twoExits()))
        val quic = rules.indexOfFirst { it.optString("network") == "udp" && it.optString("port") == "443" }
        assertTrue(quic >= 0)
        assertEquals(AppRouteConfig.BLOCK, rules[quic].getString("outboundTag"))
        assertTrue(quic < rules.indexOfFirst { it.has("process") })
    }

    @Test fun mixedQuicKeepsProxyAndFilteredDirectClosedButAllowsPlainDirect() {
        val proxy = twoExits().first()
        val direct = AppExit("direct", AppExit.directOutbound(), listOf(10404))
        val filtered = AppExit("filtered", AppExit.directOutbound(), listOf(10505), blocked = listOf("example.org"))
        val rows = rules(AppRouteConfig.build(listOf(proxy, direct, filtered)))
        val guards = rows.filter { it.optString("network") == "udp" && it.optString("port") == "443" }
        assertTrue(guards.isNotEmpty())
        assertTrue(guards.all { it.has("process") && it.optString("outboundTag") == AppRouteConfig.BLOCK })
        fun hasGuard(uid: String) = guards.any { it.optJSONArray("process")?.toString()?.contains("\"$uid\"") == true }
        assertTrue(hasGuard("10101")); assertTrue(hasGuard("10505")); assertFalse(hasGuard("10404"))
        assertTrue(rows.any { it.optString("outboundTag") == "direct" && it.optJSONArray("process")?.toString()?.contains("10404") == true })
        assertEquals(AppRouteConfig.BLOCK, rows.last().getString("outboundTag"))
    }

    @Test fun remoteQuicProofIsPerExitAndCannotBypassFilters() {
        val one = twoExits()[0].copy(quicVerified = true)
        val two = twoExits()[1]
        val filtered = one.copy(tag = "filtered", uids = listOf(10505), blocked = listOf("example.org"))
        val rows = rules(AppRouteConfig.build(listOf(one, two, filtered)))
        val guards = rows.filter { it.optString("network") == "udp" && it.optString("port") == "443" }
        fun guarded(uid: String) = guards.any { it.optJSONArray("process")?.toString()?.contains("\"$uid\"") == true }
        assertFalse(guarded("10101")); assertTrue(guarded("10202")); assertTrue(guarded("10505"))
        assertTrue(rows.any { it.optString("outboundTag") == one.tag && it.optJSONArray("process")?.toString()?.contains("10101") == true })
        assertEquals(AppRouteConfig.BLOCK, rows.last().getString("outboundTag"))
        assertFalse(one.copy(quicVerified = false).quicAllowed)
        assertFalse(filtered.quicAllowed)
    }

    @Test fun dnsStartsWithTheFastestExitAndKeepsStaleAnswers() {
        val exits = twoExits().mapIndexed { i, e -> e.copy(latencyMs = if (i == 0) 1300L else 300L) }
        val json = AppRouteConfig.build(exits)
        val dns = JSONObject(json).getJSONObject("dns")
        assertEquals(AppRouteConfig.dnsUrl(0), dns.getJSONArray("servers").getJSONObject(0).getString("address"))
        assertEquals("первый DNS идёт через самый быстрый выход", bare(exits[1].outbound), dnsTargets(json).first())
        assertTrue(dns.getBoolean("serveStale"))
        assertEquals(3600, dns.getInt("serveExpiredTTL"))
    }

    @Test fun classicProxiesUseTheCheckedAddress() {
        val socks = AppRouteConfig.outbound(server("socks5://u:p@proxy.example.com:1080"), ip)
        val entry = socks.getJSONObject("settings").getJSONArray("servers").getJSONObject(0)
        assertEquals("socks", socks.getString("protocol"))
        assertEquals("11.2.3.4", entry.getString("address"))
        assertEquals("u", entry.getJSONArray("users").getJSONObject(0).getString("user"))
        val tls = AppRouteConfig.outbound(server("https://proxy.example.com:8443"), ip)
        assertEquals("http", tls.getString("protocol"))
        val settings = tls.getJSONObject("streamSettings").getJSONObject("tlsSettings")
        assertEquals("proxy.example.com", settings.getString("serverName"))
        assertFalse(settings.optBoolean("allowInsecure"))
    }

    @Test fun unsupportedAndConflictingCardsAreRefused() {
        assertFalse(AppRoutes.supported(Protocol.OPENVPN))
        assertTrue(AppRoutes.supported(Protocol.HYSTERIA2))
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.outbound(server("socks4://1.2.3.4:1080"), ip) }
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.build(emptyList()) }
        val outbound = AppRouteConfig.outbound(server("socks5://1.2.3.4:1080"), ip)
        assertThrows(IllegalArgumentException::class.java) {
            AppRouteConfig.build(listOf(AppExit("a", outbound, listOf(10101)), AppExit("b", outbound, listOf(10101))))
        }
    }

    @Test fun socks4GoesThroughALocalPasswordProtectedRelay() {
        val record = server("socks4://11.2.3.4:4145")
        val outbound = AppRouteConfig.outbound(record, ip, AppProbe(40100, "card", "relay-secret"))
        assertEquals("socks", outbound.getString("protocol"))
        val entry = outbound.getJSONObject("settings").getJSONArray("servers").getJSONObject(0)
        assertEquals("127.0.0.1", entry.getString("address"))
        assertEquals(40100, entry.getInt("port"))
        assertEquals("relay-secret", entry.getJSONArray("users").getJSONObject(0).getString("pass"))
        assertTrue(AppRoutes.supported(Protocol.SOCKS4A))
        assertFalse(AppRoutes.worksWithDecrypt(Protocol.SOCKS4))
        assertTrue(AppRoutes.worksWithDecrypt(Protocol.SOCKS4A))
    }

    @Test fun singBoxCardUsesOnlyAnAuthenticatedLoopbackExit() {
        val record = server("anytls://secret@tls.example:443")
        assertFalse(AppRoutes.usable(record.copy(userProvided = false)))
        assertTrue(AppRoutes.usable(record.copy(userProvided = true)))
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.outbound(record, ip) }
        val outbound = AppRouteConfig.outbound(record, ip, AppProbe(40101, "card", "secret"))
        val sock = outbound.getJSONObject("settings").getJSONArray("servers").getJSONObject(0)
        assertEquals("127.0.0.1", sock.getString("address"))
        assertEquals("secret", sock.getJSONArray("users").getJSONObject(0).getString("pass"))
    }

    @Test fun relaysCarrySocks4KeepTheirPortAndCloseWhenUnused() {
        FakeWeb { _, _ -> 200 to "via-card-relay" }.start().use { web -> FakeProxy(FakeProxy.Kind.SOCKS4).start().use { outer ->
            val relays = AppRelays()
            try {
                val upstream = Upstream(Protocol.SOCKS4, "127.0.0.1", outer.port)
                val first = relays.endpoint(1, upstream)
                assertEquals("тот же сервер — тот же вход", first, relays.endpoint(1, upstream))
                val second = relays.endpoint(2, upstream)
                assertNotEquals(first.port, second.port)
                assertNotEquals(first.password, second.password)
                fun through(entry: AppProbe, password: String = entry.password) = ProxyClient.fetch(
                    Upstream(Protocol.SOCKS5, "127.0.0.1", entry.port, entry.user, password), "http://11.9.9.9:${web.port}/", 3000).body
                assertEquals("via-card-relay", through(first))
                assertThrows(java.io.IOException::class.java) { through(first, "wrong-password") }
                relays.retain(setOf(2L))
                assertThrows(java.io.IOException::class.java) { through(first) }
                assertEquals("via-card-relay", through(second))
                relays.clear()
                assertThrows(java.io.IOException::class.java) { through(second) }
            } finally { relays.clear() }
        } }
    }

    @Test fun selfTestEntriesAreLocalAuthenticatedAndBoundToTheirExit() {
        val json = AppRouteConfig.build(twoExits(), listOf(AppProbe(40001, "probe", "secret-1"), AppProbe(40002, "probe", "secret-2")), "info")
        val inbounds = JSONObject(json).getJSONArray("inbounds")
        assertEquals(3, inbounds.length())
        for (i in 1..2) {
            val inbound = inbounds.getJSONObject(i)
            assertEquals("127.0.0.1", inbound.getString("listen"))
            assertEquals("password", inbound.getJSONObject("settings").getString("auth"))
            assertEquals("app-probe-app-exit-${i - 1}", inbound.getString("tag"))
            assertTrue(rules(json).any { it.inboundTag() == inbound.getString("tag") && it.getString("outboundTag") == "app-exit-${i - 1}" })
        }
        assertEquals(AppRouteConfig.BLOCK, rules(json).last().getString("outboundTag"))
    }

    private fun described(server: String, uids: List<Int>, port: Int = 1080, decrypt: Boolean = false, sites: List<String> = emptyList()) =
        AppRouteConfig.named(AppExit(server, AppRouteConfig.outbound(server("socks5://11.0.0.$server:$port"), null), uids,
            decrypt = decrypt, sites = sites), "exit")

    @Test fun anotherCardsChangeKeepsTheExitAndItsTag() {
        val a = described("1", listOf(10101))
        val b = described("2", listOf(10202))
        assertEquals("приложение добавлено в карточку: выход тот же", a.tag, described("1", listOf(10101, 10404)).tag)
        assertNotEquals(a.tag, described("3", listOf(10101)).tag)
        assertNotEquals(a.tag, described("1", listOf(10101), decrypt = true).tag)
        assertNotEquals(a.tag, described("1", listOf(10101), sites = listOf("europe.example")).tag)

        val before = AppRouteConfig.plan(listOf(a, b.copy(latencyMs = 900)))
        val after = AppRouteConfig.plan(listOf(described("3", listOf(10101)), b.copy(latencyMs = 900)))
        assertTrue("выход второй карточки остаётся", b.tag in before.outbounds && b.tag in after.outbounds)
        assertFalse("прежний выход первой убирается вместе с соединениями", a.tag in after.outbounds)
        assertEquals(before.outbounds.getValue(b.tag).toString(), after.outbounds.getValue(b.tag).toString())
        // Копии выходов для DNS названы по содержимому: прежний сервер не остаётся у DNS под той же меткой.
        before.outbounds.keys.intersect(after.outbounds.keys).forEach {
            assertEquals(before.outbounds.getValue(it).toString(), after.outbounds.getValue(it).toString())
        }
    }

    @Test fun onlyMovedOrRemovedAppsAreCut() {
        val before = mapOf(10101 to "a", 10202 to "b", 10303 to "b")
        assertEquals(emptyList<Int>(), AppDiff.moved(before, before + (10404 to "c")))
        assertEquals(listOf(10101), AppDiff.moved(before, before + (10101 to "c")))
        assertEquals(listOf(10303), AppDiff.moved(before, before - 10303))
    }

    @Test fun theCoreStartsClosedAndCardsArriveLater() {
        val base = JSONObject(AppRouteConfig.base())
        assertEquals("blackhole", base.items("outbounds").first().getString("protocol"))
        assertEquals(listOf(AppRouteConfig.BLOCK, AppRouteConfig.DNS_OUT), base.items("outbounds").map { it.getString("tag") })
        assertEquals(1, base.items("inbounds").size)
        assertEquals(listOf(AppRouteConfig.BLOCK), rules(base.toString()).map { it.getString("outboundTag") })
    }

    /** Образец для Go-проверки библиотеки: настоящий Xray должен принять всё, что строит приложение. */
    @Test fun sampleForTheLibraryCheckIsWritten() {
        val folder = System.getProperty("contour.ui.snapshots") ?: return
        val exits = listOf(
            described("1", listOf(10101), sites = listOf("europe.example")).copy(decrypt = true),
            AppRouteConfig.named(AppExit("-1", AppExit.directOutbound(), listOf(10202), 0), "exit"),
            AppRouteConfig.named(AppExit("2", twoExits()[1].outbound, listOf(10303)), "exit"),
            AppRouteConfig.named(AppExit("3", AppRouteConfig.outbound(server("https://proxy.example.com:8443"), ip), listOf(10404)), "exit"),
            AppRouteConfig.named(AppExit.blocked("4", listOf(10505)), "exit"))
        val via = AppRouteConfig.named(AppExit("5", AppRouteConfig.outbound(server("http://u:p@11.0.0.9:80"), null), emptyList()), "site")
        val wired = exits.map { if (it.sites.isEmpty()) it else it.copy(sitesVia = via.tag) }
        val options = AppRouteOptions(hosts = mapOf("a.example" to listOf("203.0.113.7")),
            mitm = MitmSetup("CERT", "KEY", "KEYLOG", mapOf(wired[0].tag to (41001 to 41002))))
        val probes = (wired + via).mapIndexed { i, _ -> AppProbe(42001 + i, "probe", "secret") }
        val plan = AppRouteConfig.plan(wired, probes, options, listOf(via))
        val sample = JSONObject().put("base", JSONObject(AppRouteConfig.base(options)))
            .put("outbounds", org.json.JSONArray(plan.outbounds.values.toList()))
            .put("inbounds", org.json.JSONArray(plan.inbounds.values.toList())).put("routing", plan.routing)
        java.io.File(folder).apply { mkdirs() }.resolve("xray-plan.json").writeText(sample.toString(1))
    }

    private fun ref(name: String) = AppRef("pkg.$name", name)

    @Test fun thereIsNoLimitOnCards() {
        val many = (1..60).map { AppRoute("pkg.$it", "$it", it.toLong()) }
        assertEquals(many, AppRoutes.decode(AppRoutes.encode(many)))
    }

    @Test fun oneCardHoldsSeveralApps() {
        val made = AppRoutes.newCards(emptyList(), listOf(ref("a"), ref("b"), ref("c")), together = true)
        val card = made.single()
        assertEquals(listOf("pkg.a", "pkg.b", "pkg.c"), card.packages)
        assertEquals("a +2", card.title)
        assertEquals(made, AppRoutes.decode(AppRoutes.encode(made)))
        assertEquals(3, AppRoutes.newCards(emptyList(), listOf(ref("a"), ref("b"), ref("c")), together = false).size)
        assertEquals("приложение из другой карточки не дублируется", listOf("pkg.d"),
            AppRoutes.newCards(made, listOf(ref("a"), ref("d")), together = true).single().packages)
        assertEquals(listOf("pkg.a", "pkg.b", "pkg.c", "pkg.d"), AppRoutes.addApps(made, card.id, listOf(ref("d"), ref("b"))).single().packages)
    }

    @Test fun removingAndSplittingAppsKeepsCardNamesApart() {
        val start = listOf(AppRoute("pkg.a", "a", 5, record = true, extra = listOf(ref("b"), ref("c"))))
        val shorter = AppRoutes.removeApp(start, "pkg.a", "pkg.a")
        assertEquals("имя карточки не меняется, когда убрано первое приложение", "pkg.a", shorter.single().id)
        assertEquals(listOf("pkg.b", "pkg.c"), shorter.single().packages)
        // Убранное приложение возвращается отдельной карточкой: её имя не должно совпасть с прежним.
        val again = shorter + AppRoutes.newCards(shorter, listOf(ref("a")), together = false)
        assertEquals(2, again.map { it.id }.distinct().size)
        assertEquals(again, AppRoutes.decode(AppRoutes.encode(again)))
        val split = AppRoutes.splitApp(start, "pkg.a", "pkg.a")
        assertEquals(listOf(listOf("pkg.b", "pkg.c"), listOf("pkg.a")), split.map { it.packages })
        assertEquals(2, split.map { it.id }.distinct().size)
        assertTrue("настройки переходят в новую карточку", split.all { it.serverId == 5L && it.record })
        assertEquals(emptyList<AppRoute>(), AppRoutes.removeApp(listOf(AppRoute("pkg.a", "a")), "pkg.a", "pkg.a"))
    }

    @Test fun reportLinesLoseCredentials() {
        val line = "dial vless://11111111-2222-3333-4444-555555555555@vpn.example.com password=hunter2 socks5://user:pw@1.2.3.4:1080"
        val safe = AppRoutes.redact(line)
        assertFalse(safe.contains("11111111-2222"))
        assertFalse(safe.contains("hunter2"))
        assertFalse(safe.contains("user:pw"))
    }

    private fun record(id: Long, country: String, score: Int, reserve: Boolean = false, status: ServerStatus = ServerStatus.VERIFIED) =
        server("socks5://11.0.0.$id:1080").copy(id = id, country = country, score = score, reserve = reserve, status = status, https = true)

    @Test fun replacementKeepsOwnBackupsFirstAndStaysInTheSameCountry() {
        val card = AppRoute("a", "A", 1, reserve = listOf(2))
        val pool = listOf(record(3, "US", 90), record(4, "DE", 99), record(5, "US", 40, reserve = true), record(6, "US", 95, status = ServerStatus.DEAD))
        assertEquals(listOf(2L, 5L, 3L), AppReserve.candidates(card, record(1, "US", 50), pool, setOf(1L)))
        assertEquals(listOf(2L, 5L, 4L, 3L), AppReserve.candidates(card.copy(anyCountry = true), record(1, "US", 50), pool, setOf(1L)))
        assertEquals(listOf(2L), AppReserve.candidates(card.copy(autoReserve = false), record(1, "US", 50), pool, setOf(1L)))
        assertEquals("страна неизвестна: чужую не подставляем", listOf(2L), AppReserve.candidates(card, record(1, "", 50), pool, setOf(1L)))
    }

    @Test fun appsAreNotOfferedProxiesThatOnlyAnswerPlainHttp() {
        val db = UceDatabase(androidx.test.core.app.ApplicationProvider.getApplicationContext(), AesCipher(ByteArray(32) { it.toByte() }), null)
        fun add(link: String, userProvided: Boolean, https: Boolean?) {
            val parsed = LinkParser.parse(link, "t", userProvided)!!
            db.insert(listOf(parsed))
            val saved = db.page(Category.ALL, limit = 20).first { it.host == parsed.host }
            if (https != null) db.record(saved.id, CheckResult(Outcome.SUCCESS, 100, https = https))
        }
        add("http://11.0.0.1:80", false, false)
        add("http://11.0.0.2:80", false, true)
        add("socks5://11.0.0.3:1080", false, null)
        add("socks5://11.0.0.4:1080", true, null)
        add("socks4://11.0.0.5:1080", false, true)
        add("vless://11111111-2222-3333-4444-555555555555@11.0.0.6:443?security=tls&sni=vpn.example.com&type=tcp", false, null)
        add("http://11.0.0.7:80", true, false)
        add("anytls://secret@11.0.0.8:443", true, null)
        add("anytls://secret@11.0.0.9:443", false, true)
        add("anytls://secret@11.0.0.10:443", true, false)
        val all = db.page(Category.ALL, limit = 20)
        val offered = db.page(Category.ALL, limit = 20, forApps = true)
        assertEquals(setOf("11.0.0.2", "11.0.0.4", "11.0.0.5", "11.0.0.6", "11.0.0.8"), offered.map { it.host }.toSet())
        assertEquals("запрос и правило карточки совпадают", all.filter { AppRoutes.usable(it) }.map { it.id }.toSet(), offered.map { it.id }.toSet())
        assertEquals(5, db.count(Category.ALL, forApps = true))
        assertEquals(HiddenServers(unproven = 5, unsupported = 0), db.hiddenFromApps(Category.ALL))
        assertEquals(setOf("11.0.0.2", "11.0.0.5"), db.candidates(forApps = true).map { it.host }.toSet())
        db.close()
    }

    @Test fun severalMarkedServersAndRotationPeriodSurviveStorage() {
        val card = AppRoute("a", "A", 1, reserve = (2L..10L).toList(), rotateMinutes = 30)
        assertEquals((1L..10L).toList(), card.chain())
        assertEquals(listOf(card), AppRoutes.decode(AppRoutes.encode(listOf(card))))
        val picked = AppRoute("a", "A").withChain((1L..14L).toList() + 1L)
        assertEquals((1L..10L).toList(), picked.chain())
        assertEquals(0, AppRoutes.decode("""[{"pkg":"a","server":1,"rotate":7}]""").single().rotateMinutes)
    }

    @Test fun scheduledChangeGoesRoundTheMarkedServers() {
        val chain = listOf(1L, 2L, 3L, 4L)
        assertEquals(listOf(2L, 3L, 4L), AppReserve.rotation(chain, 1, emptySet()))
        assertEquals(listOf(4L, 1L, 2L), AppReserve.rotation(chain, 3, emptySet()))
        assertEquals(listOf(1L, 3L), AppReserve.rotation(chain, 4, setOf(2L)))
        assertEquals("работает сервер из общего резерва: начинаем сначала", chain, AppReserve.rotation(chain, 99, emptySet()))
        assertEquals(emptyList<Long>(), AppReserve.rotation(listOf(1L), 1, emptySet()))
    }

    @Test fun oneLostCheckDoesNotSwitchTheServer() {
        val watch = FailureWatch()
        assertFalse(watch.report(1, true))
        assertFalse(watch.report(1, false))
        assertFalse(watch.report(1, true))
        assertFalse(watch.report(1, false))
        assertTrue(watch.report(1, false))
    }

    @Test fun serverSilentOnTheVeryFirstCheckFailsAtOnce() {
        val watch = FailureWatch()
        assertTrue(watch.report(7, false))
        assertFalse(watch.report(8, true))
    }

    @Test fun staleOnlyForPlainServersNotCheckedRecently() {
        val now = 10_000_000L
        val s = ServerRecord(1, "f", Protocol.SOCKS5, "1.2.3.4", 1080, link = "socks5://1.2.3.4:1080", checkedAt = now - AppPreflight.FRESH_MS - 1)
        assertTrue(AppPreflight.stale(s, now))
        assertFalse(AppPreflight.stale(s.copy(checkedAt = now - 1000), now))
        assertFalse(AppPreflight.stale(null, now))
    }

    @Test fun deadExitStaysInsideTheTunnelAndServesNoDns() {
        val exits = listOf(AppExit.blocked("app-exit-0", listOf(10101)), twoExits()[1])
        val json = AppRouteConfig.build(exits)
        val rules = rules(json)
        assertEquals("app-exit-0", rules.first { it.optJSONArray("process")?.optString(0) == "10101" }.getString("outboundTag"))
        assertEquals(setOf(bare(exits[1].outbound)), dnsTargets(json).toSet())
        val outbounds = JSONObject(json).getJSONArray("outbounds")
        assertEquals("blackhole", outbounds.getJSONObject(0).getString("protocol"))
        for (i in 0 until outbounds.length()) assertNotEquals("freedom", outbounds.getJSONObject(i).getString("protocol"))
        val allDead = AppRouteConfig.build(listOf(AppExit.blocked("x", listOf(1))))
        assertEquals("все серверы отказали: ядро работает, но DNS и приложения закрыты", listOf(AppRouteConfig.BLOCK),
            rules(allDead).filter { it.inboundTag().startsWith("app-dns-") }.map { it.getString("outboundTag") }.distinct())
    }

    @Test fun backupsSurviveStorageAndOldCardsStillLoad() {
        val card = AppRoute("a", "A", 1, reserve = listOf(2, 3), autoReserve = false, anyCountry = true)
        assertEquals(listOf(card), AppRoutes.decode(AppRoutes.encode(listOf(card))))
        assertEquals(listOf(AppRoute("a", "A", 7)), AppRoutes.decode("""[{"pkg":"a","label":"A","server":7,"enabled":true}]"""))
    }

    private fun directExit(tag: String = "app-exit-0", uid: Int = 10101) = AppExit(tag, AppExit.directOutbound(), listOf(uid), 0)
    private fun JSONObject.items(name: String) = getJSONArray(name).let { a -> (0 until a.length()).map { a.getJSONObject(it) } }
    private fun JSONObject.inboundTag() = optJSONArray("inboundTag")?.optString(0).orEmpty()
    private fun bare(outbound: JSONObject) = JSONObject(outbound.toString()).apply { remove("tag") }.toString()
    /** Куда по очереди ведёт каждый из DNS ядра: содержимое выхода без метки. */
    private fun dnsTargets(json: String): List<String> {
        val outbounds = JSONObject(json).items("outbounds")
        return rules(json).filter { it.inboundTag().startsWith("app-dns-") && !it.has("port") }
            .sortedBy { it.inboundTag() }.map { r -> bare(outbounds.first { it.getString("tag") == r.getString("outboundTag") }) }
    }

    @Test fun directCardResolvesThroughTheCoreSoOwnAddressesApply() {
        val json = AppRouteConfig.build(listOf(directExit()), options = AppRouteOptions(hosts = mapOf("site.example" to listOf("203.0.113.7")), dns = listOf("9.9.9.9")))
        val root = JSONObject(json)
        val exit = root.items("outbounds").first { it.getString("tag") == "app-exit-0" }
        assertEquals("freedom", exit.getString("protocol"))
        assertEquals("UseIPv4", exit.getJSONObject("settings").getString("domainStrategy"))
        assertEquals("203.0.113.7", root.getJSONObject("dns").getJSONObject("hosts").getString("site.example"))
        assertEquals("tcp://9.9.9.9", root.getJSONObject("dns").items("servers").first().getString("address"))
        assertEquals(setOf(bare(exit)), dnsTargets(json).toSet())
        assertEquals(AppRouteConfig.BLOCK, rules(json).last().getString("outboundTag"))
    }

    @Test fun dnsNeverGoesDirectWhileAnyCardUsesAServer() {
        val proxied = twoExits()[1]
        assertEquals(setOf(bare(proxied.outbound)), dnsTargets(AppRouteConfig.build(listOf(directExit(), proxied))).toSet())
        val dead = AppExit.blocked("app-exit-1", listOf(10202))
        val closed = AppRouteConfig.build(listOf(directExit(), dead))
        assertEquals("серверы отказали: DNS закрыт, а не открыт напрямую", setOf(bare(AppExit.blocked("", emptyList()).outbound)),
            dnsTargets(closed).toSet())
    }

    @Test fun userDnsCannotBypassTheTunnelRules() {
        assertEquals(listOf("https://dns.example/dns-query", "tcp://1.1.1.1", "9.9.9.9"),
            AppRouteConfig.userDns(listOf("https+local://dns.example/dns-query", "tcp+local://1.1.1.1", "localhost", "fakedns", "9.9.9.9")))
        val servers = JSONObject(AppRouteConfig.build(twoExits(), options = AppRouteOptions(dns = listOf("9.9.9.9")))).getJSONObject("dns").items("servers")
        assertTrue(servers.all { it.getString("address") == "tcp://9.9.9.9" })
    }

    @Test fun listedSitesTakeTheirOwnPathAndAddressesStayForAppMatching() {
        val app = directExit().copy(sites = listOf("europe.example"), sitesVia = "app-site-0")
        val via = AppExit("app-site-0", twoExits()[0].outbound, emptyList())
        val json = AppRouteConfig.build(listOf(app), siteExits = listOf(via))
        val root = JSONObject(json)
        val sniffing = root.items("inbounds").first().getJSONObject("sniffing")
        assertTrue(sniffing.getBoolean("routeOnly"))
        assertEquals("DNS ядра не зависит от списка сайтов: иначе его смена требовала бы перезапуска", 4,
            root.getJSONObject("dns").items("servers").size)
        val own = rules(json).filter { it.optJSONArray("process")?.optString(0) == "10101" }
        assertEquals(listOf("app-site-0", "app-exit-0"), own.map { it.getString("outboundTag") })
        assertEquals("domain:europe.example", own.first().getJSONArray("domain").getString(0))
        val closed = AppRouteConfig.build(listOf(app), siteExits = listOf(AppExit.blocked("app-site-0", emptyList())))
        assertEquals("blackhole", JSONObject(closed).items("outbounds").first { it.getString("tag") == "app-site-0" }.getString("protocol"))
    }

    @Test fun decryptionIsBuiltPerExitAndKeepsEachAppOnItsServer() {
        val exits = twoExits().map { it.copy(decrypt = true) }
        val setup = MitmSetup("/c/ca.crt", "/c/ca.key", "/c/keys.log", mapOf("app-exit-0" to (41001 to 41002), "app-exit-1" to (41003 to 41004)))
        val json = AppRouteConfig.build(exits, options = AppRouteOptions(mitm = setup))
        val root = JSONObject(json)
        val rules = rules(json)
        for (i in 0..1) {
            val tag = "app-exit-$i"
            assertEquals("$tag-reencrypt", rules.first { it.inboundTag() == "$tag-mitm" }.getString("outboundTag"))
            assertEquals(tag, rules.first { it.inboundTag() == "$tag-relay" }.getString("outboundTag"))
            val uid = if (i == 0) "10101" else "10202"
            val own = rules.filter { it.optJSONArray("process")?.optString(0) == uid }
            assertEquals(listOf("$tag-to-mitm", tag), own.map { it.getString("outboundTag") })
            assertEquals("443", own.first().getString("port"))
            val reencrypt = root.items("outbounds").first { it.getString("tag") == "$tag-reencrypt" }.getJSONObject("streamSettings").getJSONObject("tlsSettings")
            assertEquals("fromMitm", reencrypt.getString("serverName"))
            assertFalse(reencrypt.optBoolean("allowInsecure"))
        }
        assertTrue(root.items("inbounds").drop(1).all { it.getString("listen") == "127.0.0.1" })
        assertFalse(json.contains("\"allowInsecure\":true"))
        assertThrows(IllegalArgumentException::class.java) { AppRouteConfig.build(exits) }
    }

    @Test fun ownAddressesBypassDecryption() {
        val exit = directExit().copy(decrypt = true)
        val options = AppRouteOptions(hosts = mapOf("a.example" to listOf("203.0.113.7"), "ads.example" to listOf("0.0.0.0")),
            mitm = MitmSetup("c", "k", "l", mapOf("app-exit-0" to (41001 to 41002))))
        val own = rules(AppRouteConfig.build(listOf(exit), options = options)).filter { it.has("process") }
        assertEquals("[\"203.0.113.7\"]", own.first().getJSONArray("ip").toString())
        assertEquals("app-exit-0", own.first().getString("outboundTag"))
    }

    @Test fun directIsNeverAReserveAndNewCardOptionsSurviveStorage() {
        val direct = AppRoute("a", "A", AppRoutes.DIRECT, reserve = listOf(2))
        assertEquals(listOf(AppRoutes.DIRECT), direct.chain())
        assertTrue(direct.assigned)
        assertEquals(listOf(1L, 2L), AppRoute("b", "B", 1, reserve = listOf(AppRoutes.DIRECT, 2)).chain())
        val card = AppRoute("a", "A", AppRoutes.DIRECT, record = true, decrypt = true, sites = listOf("europe.example"), siteServer = 5)
        assertEquals(listOf(card), AppRoutes.decode(AppRoutes.encode(listOf(card))))
        assertTrue(card.siteRuleActive)
        assertFalse(card.copy(siteServer = AppRoutes.DIRECT).siteRuleActive)
    }

    @Test fun siteListAcceptsLinksAndDropsJunk() {
        assertEquals(listOf("europe.example", "sub.site.test", "xn--e1afmkfd.xn--p1ai"),
            AppRoutes.parseSites("https://Europe.example/path?q=1, *.sub.site.test:443\nпример.рф 10.0.0.1 localhost europe.example"))
    }

    private fun packet(src: Int, srcPort: Int, dstPort: Int, flags: Int = 0x10): ByteArray = ByteArray(40).also { p ->
        p[0] = 0x45; p[9] = 6
        byteArrayOf(10, 10, 16, 1).copyInto(p, if (src == 0) 12 else 16)
        byteArrayOf(11, 2, 3, 4).copyInto(p, if (src == 0) 16 else 12)
        p[20] = (srcPort shr 8).toByte(); p[21] = srcPort.toByte(); p[22] = (dstPort shr 8).toByte(); p[23] = dstPort.toByte()
        p[32] = 0x50; p[33] = flags.toByte()
    }

    private fun AppPacketFilter.take(data: ByteArray, now: Long = 1000): List<Pair<ByteArray, Long>> =
        mutableListOf<Pair<ByteArray, Long>>().also { out -> offer(data, data.size, now) { p, n, t -> out += p.copyOf(n) to t } }

    private fun AppPacketFilter.writes(data: ByteArray, now: Long = 1000) = take(data, now).isNotEmpty()

    /** DNS по IPv4/UDP: запрос имени, а с адресом в [answer] — ответ на него. */
    private fun dns(id: Int, name: String, port: Int, response: Boolean, answer: ByteArray? = null): ByteArray {
        val message = java.io.ByteArrayOutputStream()
        fun u16(v: Int) { message.write(v shr 8); message.write(v and 255) }
        u16(id); u16(if (response) 0x8180 else 0x0100); u16(1); u16(if (answer != null) 1 else 0); u16(0); u16(0)
        name.split('.').forEach { message.write(it.length); message.write(it.toByteArray()) }
        message.write(0); u16(1); u16(1)
        if (answer != null) { u16(0xC00C); u16(1); u16(1); u16(0); u16(60); u16(4); message.write(answer) }
        val body = message.toByteArray()
        return ByteArray(28 + body.size).also { p ->
            p[0] = 0x45; p[9] = 17
            byteArrayOf(10, 10, 16, 1).copyInto(p, if (!response) 12 else 16)
            byteArrayOf(10, 10, 16, 2).copyInto(p, if (!response) 16 else 12)
            val src = if (response) 53 else port; val dst = if (response) port else 53
            p[20] = (src shr 8).toByte(); p[21] = src.toByte(); p[22] = (dst shr 8).toByte(); p[23] = dst.toByte()
            body.copyInto(p, 28)
        }
    }

    private val site = byteArrayOf(11, 2, 3, 4)

    @Test fun onlyAppsWithRecordingAreWritten() {
        val asked = mutableListOf<String>()
        val filter = AppPacketFilter(setOf(10101), setOf(10101, 10202)) { _, local, localPort, remote, remotePort ->
            asked += "$local:$localPort>$remote:$remotePort"
            if (localPort == 50000) 10101 else 10202
        }
        assertTrue(filter.writes(packet(0, 50000, 443, 0x02)))
        assertTrue("ответ того же соединения", filter.writes(packet(1, 443, 50000)))
        assertFalse(filter.writes(packet(0, 50001, 443, 0x02)))
        assertEquals(listOf("10.10.16.1:50000>11.2.3.4:443", "10.10.16.1:50001>11.2.3.4:443"), asked)
        assertFalse(AppPacketFilter(emptySet(), setOf(10101)) { _, _, _, _, _ -> 10101 }.writes(packet(0, 50000, 443)))
    }

    @Test fun systemDnsIsWrittenOnlyBeforeConnectionOfRecordedApp() {
        val filter = AppPacketFilter(setOf(10101), setOf(10101, 10202)) { udp, _, localPort, _, _ ->
            if (udp) -1 else if (localPort == 50000) 10101 else 10202
        }
        val query = dns(7, "mine.example", 40000, false)
        val reply = dns(7, "mine.example", 40000, true, site)
        assertFalse(filter.writes(query, 100)); assertFalse(filter.writes(reply, 120))
        assertFalse(filter.writes(dns(8, "other.example", 40001, false), 130))
        assertFalse(filter.writes(dns(8, "other.example", 40001, true, byteArrayOf(11, 9, 9, 9)), 140))
        assertFalse("соединение приложения без записи ничего не освобождает", filter.writes(packet(0, 50001, 443, 0x02), 150))
        val written = filter.take(packet(0, 50000, 443, 0x02), 200)
        assertEquals("запрос, ответ и сам SYN", listOf(100L, 120L, 200L), written.map { it.second })
        assertArrayEquals(query, written[0].first); assertArrayEquals(reply, written[1].first)
        assertEquals("повторно не пишется", 1, filter.take(packet(0, 50000, 443), 210).size)
    }

    @Test fun pairedLookupOfSameNameGoesTogetherAndOldOrForgottenOnesDoNot() {
        fun filter() = AppPacketFilter(setOf(10101), setOf(10101, 10202)) { udp, _, _, _, _ -> if (udp) -1 else 10101 }
        val paired = filter()
        paired.take(dns(1, "mine.example", 40000, false), 100); paired.take(dns(2, "mine.example", 40001, false), 101)
        paired.take(dns(2, "mine.example", 40001, true), 110); paired.take(dns(1, "mine.example", 40000, true, site), 120)
        assertEquals(5, paired.take(packet(0, 50000, 443, 0x02), 200).size)
        val old = filter()
        old.take(dns(1, "mine.example", 40000, false), 100); old.take(dns(1, "mine.example", 40000, true, site), 120)
        assertEquals(1, old.take(packet(0, 50000, 443, 0x02), 100 + 6 * 60_000L).size)
        val cleared = filter()
        cleared.take(dns(1, "mine.example", 40000, false), 100); cleared.take(dns(1, "mine.example", 40000, true, site), 120)
        cleared.forget()
        assertEquals(1, cleared.take(packet(0, 50000, 443, 0x02), 200).size)
    }

    @Test fun dnsWithKnownOwnerIsDecidedAtOnce() {
        val filter = AppPacketFilter(setOf(10101), setOf(10101, 10202)) { udp, _, localPort, _, _ ->
            if (!udp) 10101 else if (localPort == 40000) 10101 else 10202
        }
        assertTrue(filter.writes(dns(1, "mine.example", 40000, false)))
        assertTrue(filter.writes(dns(1, "mine.example", 40000, true, site)))
        assertFalse(filter.writes(dns(2, "theirs.example", 40002, false)))
        assertFalse(filter.writes(dns(2, "theirs.example", 40002, true, site)))
        assertEquals("чужой запрос не всплывает", 1, filter.take(packet(0, 50000, 443, 0x02)).size)
        val all = AppPacketFilter(setOf(10101), setOf(10101)) { _, _, _, _, _ -> -1 }
        assertTrue("записываются все приложения туннеля", all.writes(dns(3, "any.example", 40003, false)))
    }

    @Test fun cardsSurviveStorage() {
        val cards = listOf(AppRoute("org.telegram.messenger", "Telegram", 5), AppRoute("com.google.android.youtube", "YouTube", 7, false))
        assertEquals(cards, AppRoutes.decode(AppRoutes.encode(cards)))
        assertEquals(emptyList<AppRoute>(), AppRoutes.decode("not json"))
    }
}
