package ms.contour.scope.uce

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.*
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import ms.contour.scope.keys.KeyItem
import java.security.KeyPairGenerator
import java.security.Signature
import java.security.spec.ECGenParameterSpec
import java.util.Base64
import java.util.concurrent.atomic.AtomicInteger

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class UceStorageTest {
    private val cipher = AesCipher(ByteArray(32) { it.toByte() })
    private lateinit var db: UceDatabase
    private val bundled = """{"format":1,"version":1,"sources":[{"id":"a","name":"A","url":"https://example.com/a.txt","protocol":"http","period":60}]}"""

    @get:org.junit.Rule val timeout: org.junit.rules.Timeout = org.junit.rules.Timeout.builder().withTimeout(5, java.util.concurrent.TimeUnit.MINUTES).withLookingForStuckThread(true).build()

    @Before fun open() { db = UceDatabase(ApplicationProvider.getApplicationContext(), cipher, null) }
    @After fun close() = db.close()

    private fun record(i: Int) = LinkParser.parse("http://11.${i shr 16 and 255}.${i shr 8 and 255}.${i and 255}:8080", "load", false)!!

    @Test fun sourceScanReceiptCannotReenableOrReorderSources() {
        val registry = SourceRegistry(db) { bundled }
        val first = registry.all().single()
        val second = registry.addUser("Second", "https://example.com/second", Protocol.HTTP)
        val order = listOf(first.id, second.id)
        // Scanner holds the old enabled snapshot, user switches that source off.
        registry.setEnabled(first.id, false)
        registry.recordFetch(first.copy(fetchedAt = 100, received = 45, httpStatus = 200), 10, 3)
        registry.recordChecks(first.id, 22, 5)
        assertEquals(order, registry.all().map { it.id })
        val after = registry.all().first()
        assertFalse(after.enabled)
        assertEquals(45, after.received)
        assertEquals(22, after.checked)
        assertEquals(5, after.working)
        registry.setEnabled(first.id, true)
        assertTrue(registry.all().first().enabled)
        assertEquals(order, registry.all().map { it.id })
    }

    @Test fun staleFetchCannotOverwriteEditedOrRecreateDeletedSource() {
        val registry = SourceRegistry(db) { bundled }
        registry.all()
        val source = registry.addUser("Original", "https://example.com/old", Protocol.HTTP)
        registry.modify(source.id) { it.copy(name = "Edited", url = "https://example.com/new", enabled = false) }
        registry.recordFetch(source.copy(fetchedAt = 100, received = 45), 12, 4)
        val edited = registry.all().last()
        assertEquals("Edited", edited.name)
        assertFalse(edited.enabled)
        assertEquals(0, edited.received)
        registry.delete(edited)
        registry.recordFetch(source.copy(fetchedAt = 100, received = 45), 12, 4)
        assertTrue(registry.all().none { it.id == source.id })
    }

    @Test fun insertDeduplicatesAndSealsSecrets() {
        val secret = LinkParser.parse("socks5://user:topsecret@1.2.3.4:1080", "s", true)!!
        assertEquals(1, db.insert(listOf(secret, secret)))
        assertEquals(0, db.insert(listOf(secret)))
        db.readableDatabase.rawQuery("SELECT link, fingerprint, name FROM connection_servers", null).use {
            it.moveToFirst(); for (i in 0..2) assertFalse(it.getString(i).contains("topsecret"))
        }
        assertEquals(secret.link, db.page(Category.ALL).single().link)
    }

    /** Экспорт в JSON требует настоящего org.json, поэтому тест выполняется в Robolectric. */
    @Test fun exportHidesSecrets() {
        val list = listOf(LinkParser.parse("socks5://user:topsecret@1.2.3.4:1080", "s", true)!!, LinkParser.parse("http://5.6.7.8:80", "s", true)!!)
        for (format in Exporter.Format.entries) {
            val text = Exporter.export(list, format, false)
            assertFalse(format.name, text.contains("topsecret"))
            if (format == Exporter.Format.BASE64) assertFalse(String(java.util.Base64.getDecoder().decode(text)).contains("topsecret"))
        }
        assertTrue(Exporter.export(list, Exporter.Format.LINKS, true).contains("topsecret"))
    }

    @Test fun workingServersAreListedFirst() {
        db.insert((1..4).map { record(it) })
        val ids = db.page(Category.ALL, sort = SortOrder.NEWEST).map { it.id }.sorted()
        db.record(ids[0], CheckResult(Outcome.FAILURE, reason = "x"))
        db.record(ids[2], CheckResult(Outcome.SUCCESS, 3000, https = false))
        val order = db.page(Category.ALL).map { it.id }
        assertEquals(ids[2], order.first()); assertEquals(ids[0], order.last())
    }

    @Test fun clearBaseKeepsOwnAndFavoritesAndBlocklist() {
        val own = LinkParser.parse("http://5.6.7.8:80", "user", true)!!
        db.insert(listOf(own) + (1..4).map { record(it) })
        val public = db.page(Category.ALL, sort = SortOrder.NEWEST).filter { !it.userProvided }
        db.setFavorite(public[0], true)
        db.block(public[1], "x")
        db.record(public[2].id, CheckResult(Outcome.SUCCESS, 100, https = true))
        assertEquals(3, db.clearServers(keepOwn = true))
        assertEquals(setOf("5.6.7.8:80", public[0].endpoint), db.page(Category.ALL).map { it.endpoint }.toSet())
        assertEquals(0, db.checkTotals().first)
        assertEquals(2, db.clearServers(keepOwn = false))
        assertEquals(0, db.count(Category.ALL))
        // Исключённый не возвращается рабочим после повторной загрузки.
        db.insert(listOf(1, 2, 3, 4).map { record(it) })
        assertTrue(db.page(Category.ALL).none { it.fingerprint == public[1].fingerprint && !it.blocked })
        assertEquals(0, db.count(Category.FAVORITE))
    }

    @Test fun unsafeAddressIsQuarantinedAtOnce() {
        db.insert(listOf(record(1)))
        val id = db.page(Category.ALL).single().id
        db.record(id, CheckResult(Outcome.FAILURE, reason = "внутренний адрес", quarantine = true))
        assertEquals(ServerStatus.QUARANTINED, db.byId(id)!!.status)
        assertEquals(1, db.count(Category.ALL))
    }

    @Test fun brokenSourceWaitsLongerAfterEachError() {
        val source = Source("s", "S", "https://example.com/a.txt", periodMinutes = 60, fetchedAt = 1_000_000)
        assertTrue(source.dueForFetch(1_000_001))
        val failed = source.copy(errors = 2)
        assertFalse(failed.dueForFetch(1_000_000 + 239 * 60_000L))
        assertTrue(failed.dueForFetch(1_000_000 + 240 * 60_000L))
        assertTrue(source.copy(errors = 30).dueForFetch(1_000_000 + 24 * 3_600_000L))
    }

    @Test fun xrayDnsAvoidsUdpOnlyForTcpOnlyOutbounds() {
        fun dns(link: String) = org.json.JSONObject(ms.contour.scope.XrayConfigBuilder.build(link, null).json).getJSONObject("dns").getJSONArray("servers").getString(0)
        assertTrue(dns("httpproxy://11.1.1.1:8080").startsWith("https://"))
        assertTrue(dns("socks5://uce:password-123456@127.0.0.1:10821#UCE%20relay").startsWith("https://"))
        assertEquals("1.1.1.1", dns("socks5://11.1.1.1:1080"))
    }

    @Test fun allTablesExist() {
        val names = db.readableDatabase.rawQuery("SELECT name FROM sqlite_master WHERE type='table'", null).use { c ->
            buildList { while (c.moveToNext()) add(c.getString(0)) }
        }
        for (t in listOf("servers", "sources", "source_links", "candidates", "checks", "statistics", "favorites", "blocklist", "sessions", "settings"))
            assertTrue(t, "connection_$t" in names)
    }

    @Test fun recordStoresHistoryAndBlocklistSurvivesReimport() {
        db.insert(listOf(record(1)))
        var s = db.page(Category.ALL).single()
        db.record(s.id, CheckResult(Outcome.SUCCESS, 120, https = true))
        assertEquals(1, db.history(s.id).size); assertEquals(1, db.count(Category.WORKING))
        db.setFavorite(db.byId(s.id)!!, true)
        db.block(db.byId(s.id)!!, "test"); assertEquals(0, db.count(Category.ALL)); assertEquals(1, db.count(Category.BLOCKED))
        db.delete(listOf(s.id)); db.insert(listOf(record(1)))
        assertEquals(1, db.count(Category.BLOCKED))
        s = db.page(Category.BLOCKED).single(); assertTrue(s.favorite)
    }

    @Test fun migrationIsRepeatableAndKeepsData() {
        val registry = SourceRegistry(db) { bundled }
        val data = LegacyData(
            listOf(KeyItem("http://1.2.3.4:80", "a", "http", "1.2.3.4", 80, "x", 5L), KeyItem("socks5://5.6.7.8:1080", "b", "socks", "5.6.7.8", 1080, "x", 6L),
                KeyItem("garbage", "c", "?", "", 0, "x", 7L)),
            listOf("socks5://u:p@10.0.0.2:1080"), listOf("socks5://5.6.7.8:1080" to "плохой"), listOf("https://example.com/mine.txt"))
        val first = Migration.run(db, registry, data)
        assertEquals(3, first.servers); assertEquals(1, first.skipped); assertEquals(1, first.sources)
        val second = Migration.run(db, registry, data)
        assertEquals(0, second.servers); assertEquals(0, second.sources)
        assertEquals(2, db.count(Category.ALL)); assertEquals(1, db.count(Category.BLOCKED))
        assertFalse(Migration.needed(db))
        assertEquals(3, data.keys.size)
    }

    @Test fun exclusiveWorkingCountsOneSourceOnly() {
        db.insert(listOf(record(1).copy(sourceId = "a"), record(2).copy(sourceId = "a")))
        db.insert(listOf(record(2).copy(sourceId = "b"), record(3).copy(sourceId = "b")))
        db.page(Category.ALL).forEach { db.record(it.id, CheckResult(Outcome.SUCCESS, 100, https = true)) }
        assertEquals(mapOf("a" to 1, "b" to 1), db.exclusiveWorkingBySource())
    }

    @Test fun notModifiedKeepsSourceStats() = runBlocking {
        val source = Source("s", "Source", "https://example.com/list", received = 20, unique = 5, checked = 8,
            working = 3, etag = "old")
        val cached = source.copy(importKey = SourceImportCache.key(source, emptySet()))
        var saved: Source? = null
        val scanner = Scanner(ScanLimits(1, 1, 1, 1), { SourceLoad(it, 304, emptySequence(), 10, "", importKey = it.importKey) },
            { error("304 must not import") }, { null }, { ServerValidator { error("304 must not check") } }, { _, _ -> null }, { saved = it })
        scanner.run(listOf(cached))
        assertEquals(304, saved?.httpStatus)
        assertEquals(20, saved?.received)
        assertEquals(5, saved?.unique)
        assertEquals(0, saved?.errors)
        assertEquals("old", saved?.etag)
    }

    @Test fun failedTransactionLeavesNothing() {
        runCatching { db.transaction { db.insert(listOf(record(1))); error("сбой") } }
        assertEquals(0, db.count(Category.ALL))
    }

    @Test fun apkCatalogUpgradePreservesExistingSourcesAndAddsNewOnes() {
        val old = SourceRegistry(db) { bundled }
        val a = old.all().single()
        old.save(a.copy(enabled = false, checked = 25, working = 7))
        val mine = old.addUser("mine", "https://example.com/mine.txt", Protocol.SOCKS5)
        // Simulate an installation made before the bundled-version marker existed.
        db.putSetting("registry.bundledVersion", "0")
        val next = """{"format":1,"version":2,"sources":[{"id":"a","name":"A2","url":"https://example.com/a.txt","protocol":"http","period":60},{"id":"b","name":"B","url":"https://example.com/b.txt","protocol":"","period":180}]}"""
        val upgraded = SourceRegistry(db) { next }
        val rows = upgraded.all().associateBy { it.id }
        assertEquals(setOf("a", "b", mine.id), rows.keys)
        assertFalse(rows.getValue("a").enabled)
        assertEquals(25, rows.getValue("a").checked)
        assertEquals(7, rows.getValue("a").working)
        assertEquals(mine, rows.getValue(mine.id))
        assertTrue(rows.getValue("b").enabled)
        assertEquals(2, upgraded.version)
        upgraded.save(rows.getValue("b").copy(enabled = false))
        assertFalse(upgraded.all().single { it.id == "b" }.enabled)
    }

    @Test fun apkCatalogDoesNotReplaceNewerSignedRegistry() {
        val old = SourceRegistry(db) { bundled }
        old.all()
        val signed = """{"format":1,"version":4,"sources":[{"id":"signed","name":"Signed","url":"https://example.com/signed.txt","protocol":"","period":60}]}""".toByteArray()
        val pair = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
        val signature = Base64.getEncoder().encodeToString(Signature.getInstance("SHA256withECDSA").run {
            initSign(pair.private); update(signed); sign()
        })
        val key = Base64.getEncoder().encodeToString(pair.public.encoded)
        old.install(signed, signature, key)
        val newerApk = SourceRegistry(db) { bundled.replace("\"version\":1", "\"version\":2") }
        assertEquals("signed", newerApk.all().single().id)
        assertEquals(4, newerApk.version)
        assertTrue(newerApk.rollback())
        assertEquals("a", newerApk.all().single().id)
        assertEquals(1, newerApk.version)
    }

    @Test fun registryUpdateRequiresSignatureAndRollsBack() {
        val registry = SourceRegistry(db) { bundled }
        assertEquals(1, registry.all().size)
        val mine = registry.addUser("mine", "https://example.com/mine.txt", null)
        val next = """{"format":1,"version":2,"sources":[{"id":"b","name":"B","url":"https://example.com/b.txt","protocol":"socks5","period":60}]}""".toByteArray()
        val pair = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
        val key = Base64.getEncoder().encodeToString(pair.public.encoded)
        val signature = Base64.getEncoder().encodeToString(Signature.getInstance("SHA256withECDSA").run { initSign(pair.private); update(next); sign() })
        assertTrue(runCatching { registry.install(next + ' '.code.toByte(), signature, key) }.isFailure)
        assertEquals(2, registry.install(next, signature, key))
        assertEquals(setOf("b", mine.id), registry.all().map { it.id }.toSet())
        assertTrue(runCatching { registry.install(next, signature, key) }.isFailure)
        assertTrue(registry.rollback())
        assertEquals(setOf("a", mine.id), registry.all().map { it.id }.toSet())
    }

    @Test fun sourceBackoffAndStates() {
        val s = Source("x", "x", "https://example.com", periodMinutes = 60, fetchedAt = 1000)
        assertEquals(SourceState.DEGRADED, s.copy(errors = 1, received = 1).state)
        assertEquals(SourceState.QUARANTINE, s.copy(errors = 6).state)
        assertTrue(s.copy(errors = 3).nextFetchAt() > s.nextFetchAt())
        assertTrue(s.copy(errors = 30).nextFetchAt() - 1000 <= 24 * 3_600_000L)
        assertFalse(SourceFetcher.validUrl("file:///etc/passwd", false))
        assertFalse(SourceFetcher.validUrl("https://user:pw@example.com/x", false))
        assertEquals("Недопустимый адрес", SourceFetcher().fetch("http://example.com", false).error)
    }

    @Test fun bundledRegistryIsValid() {
        val text = ApplicationProvider.getApplicationContext<Application>().assets.open("uce/registry.json").use { it.readBytes().toString(Charsets.UTF_8) }
        val rows = RegistryFormat.parse(text).sources
        assertTrue(rows.size >= 30)
        assertTrue(rows.map { it.url }.toSet().size == rows.size)
        assertTrue(setOf("dahono-https", "relayglass-elite-https", "vann-google-http", "morpheus-verified",
            "mrdev-vless", "mrdev-vmess", "mrdev-ss", "mrdev-trojan", "mrdev-hy2", "mrdev-tuic").all { id -> rows.any { it.id == id } })
    }

    /** Нагрузочный тест: 1 000 → 100 000 записей, постраничное чтение. Времена печатаются в отчёт CI. */
    @Test fun loadUpToHundredThousand() {
        var total = 0
        for (size in listOf(1_000, 10_000, 50_000, 100_000)) {
            var started = System.nanoTime()
            (total until size).asSequence().map { record(it) }.chunked(500).forEach { db.insert(it) }
            total = size
            val insertMs = (System.nanoTime() - started) / 1_000_000
            started = System.nanoTime()
            val page = db.page(Category.ALL, limit = 100, offset = size / 2)
            val count = db.count(Category.ALL)
            val readMs = (System.nanoTime() - started) / 1_000_000
            assertEquals(100, page.size); assertEquals(size, count)
            println("UCE_LOAD records=$size insertDeltaMs=$insertMs pageAndCountMs=$readMs")
        }
    }

    private fun scanner(validator: ServerValidator, limits: ScanLimits, items: Int) = Scanner(
        limits, { SourceLoad(it, 200, (0 until items).asSequence().map { i -> record(i) }, 1, "") },
        { batch -> val before = db.maxId(); db.insert(batch); db.idsAfter(before) }, db::byId, { validator },
        { s, r -> db.record(s.id, r) }, { })

    @Test fun scannerHonoursLimitsAndBoundedQueue() = runBlocking {
        val active = AtomicInteger(); val peak = AtomicInteger()
        val validator = ServerValidator {
            peak.accumulateAndGet(active.incrementAndGet(), ::maxOf); delay(2); active.decrementAndGet()
            CheckResult(Outcome.SUCCESS, 10, https = true)
        }
        val limits = ScanLimits(2, 4, 1, 1, queue = 20, batch = 10)
        val scanner = scanner(validator, limits, 300)
        scanner.run(listOf(Source("s1", "s", "https://example.com/1")))
        assertEquals(300, scanner.snapshot().checked); assertEquals(300, scanner.snapshot().working)
        assertTrue("peak ${peak.get()}", peak.get() <= 4)
        // Очередь ограничена: вместимость канала плюс ожидающий отправитель и занятые обработчики.
        assertTrue("queued ${scanner.maxQueued.get()}", scanner.maxQueued.get() <= 20 + limits.dns + 1)
    }

    @Test fun scannerStopsPausesAndRestarts() = runBlocking {
        repeat(5) {
            val started = CompletableDeferred<Unit>()
            val scanner = scanner({ started.complete(Unit); delay(60_000); CheckResult(Outcome.SUCCESS, 1) }, ScanLimits(1, 3, 1, 1, queue = 5, batch = 5), 50)
            // Со второго круга новых записей нет: проверяется оставшееся после остановки.
            val job = launch(kotlinx.coroutines.Dispatchers.Default) { scanner.run(listOf(Source("s", "s", "https://example.com/1")), db.untested(emptySet())) }
            kotlinx.coroutines.withTimeout(30_000) { started.await() }; scanner.pause(); assertTrue(scanner.snapshot().paused)
            job.cancelAndJoin()
            assertEquals(0, scanner.snapshot(false).active)
        }
    }

    private fun manySources(validator: ServerValidator, limits: ScanLimits, perSource: Int, governor: () -> Double = { 1.0 }, done: AtomicInteger = AtomicInteger()) = Scanner(
        limits, { source -> val base = source.id.removePrefix("s").toInt() * 1000
            SourceLoad(source, 200, (0 until perSource).asSequence().map { i -> record(base + i).copy(sourceId = source.id) }, 1, "") },
        { batch -> synchronized(this) { val before = db.maxId(); db.insert(batch); db.idsAfter(before) } }, db::byId, { validator },
        { s, r -> db.record(s.id, r) }, { done.incrementAndGet() }, governor)

    private val sources = (1..8).map { Source("s$it", "s$it", "https://example.com/$it") }

    /** Медленная проверка не задерживает источники; после остановки остаток проверяется следующим запуском. */
    @Test fun allSourcesLoadWhileChecksAreSlowAndLeftoversResume() = runBlocking {
        val done = AtomicInteger()
        val blocked = manySources({ delay(60_000); CheckResult(Outcome.SUCCESS, 1) }, ScanLimits(2, 3, 1, 1, queue = 5, batch = 10), 50, done = done)
        val job = launch(kotlinx.coroutines.Dispatchers.Default) { blocked.run(sources) }
        kotlinx.coroutines.withTimeout(60_000) { while (done.get() < 8) delay(20) }
        assertEquals(400, blocked.snapshot().planned); assertEquals(0, blocked.snapshot().checked)
        // Первую очередь разбирают TCP-проверки: в счётчик входят и уже выданные им, но ещё не взятые задания.
        assertTrue("queued ${blocked.maxQueued.get()}", blocked.maxQueued.get() <= 5 + ScanLimits(2, 3, 1, 1).tcp + 1)
        job.cancelAndJoin()
        assertEquals("Остановлено", blocked.snapshot(false).stage)
        val left = db.untested(emptySet())
        assertEquals(400, left.size)
        val next = manySources({ CheckResult(Outcome.SUCCESS, 10) }, ScanLimits(2, 8, 1, 1, queue = 5, batch = 10), 50)
        kotlinx.coroutines.withTimeout(60_000) { next.run(sources, left) }
        assertEquals(400, next.snapshot().checked); assertEquals(0, next.snapshot().added)
        assertEquals(0, db.untested(emptySet()).size); assertEquals("Готово", next.snapshot(false).stage)
    }

    @Test fun reducedIntensityStillFinishes() = runBlocking {
        val scanner = manySources({ CheckResult(Outcome.SUCCESS, 10) }, ScanLimits(2, 8, 2, 1, queue = 4, batch = 5), 10, { 0.25 })
        kotlinx.coroutines.withTimeout(60_000) { scanner.run(sources) }
        assertEquals(80, scanner.snapshot().checked)
    }

    @Test fun reducedIntensitySharesOneLimitAcrossHttpAndSocks() = runBlocking {
        val active = AtomicInteger(); val peak = AtomicInteger()
        val validator = ServerValidator {
            peak.accumulateAndGet(active.incrementAndGet(), ::maxOf)
            try { delay(20); CheckResult(Outcome.SUCCESS, 10, https = true) }
            finally { active.decrementAndGet() }
        }
        val mixed = Scanner(ScanLimits(1, 8, 1, 1, queue = 6, batch = 10),
            { source -> SourceLoad(source, 200, (0 until 60).asSequence().map { i ->
                if (i % 2 == 0) record(i)
                else LinkParser.parse("socks5://11.0.0.$i:1080", source.id, false)!!
            }, 1, "") },
            { batch -> val before = db.maxId(); db.insert(batch); db.idsAfter(before) },
            db::byId, { validator }, { server, result -> db.record(server.id, result) }, {},
            governor = { 0.5 },
            onProgress = { p -> assertEquals(p.planned, p.completed + p.remaining) })
        kotlinx.coroutines.withTimeout(60_000) { mixed.run(listOf(Source("s", "s", "https://example.com/1"))) }
        assertEquals(60, mixed.snapshot().checked)
        assertEquals(0, mixed.snapshot().remaining)
        assertTrue("combined peak ${peak.get()}", peak.get() in 1..4)
    }

    @Test fun guardedFailureIsCountedAsInconclusiveNotUnavailable() = runBlocking {
        val scan = Scanner(ScanLimits(1, 2, 1, 1),
            { source -> SourceLoad(source, 200, sequenceOf(record(1)), 1, "") },
            { batch -> val before = db.maxId(); db.insert(batch); db.idsAfter(before) },
            db::byId, { ServerValidator { CheckResult(Outcome.FAILURE) } },
            { server, result -> db.record(server.id, result) }, {},
            filterResult = { it.copy(outcome = Outcome.INCONCLUSIVE, reason = "Нет базовой сети") })
        scan.run(listOf(Source("s", "s", "https://example.com/1")))
        assertEquals(1, scan.snapshot().checked)
        assertEquals(1, scan.snapshot().inconclusive)
        assertEquals(0, scan.snapshot().remaining)
        assertEquals(ServerStatus.INCONCLUSIVE, db.page(Category.ALL).single().status)
        assertEquals(0, db.page(Category.ALL).single().failureStreak)
    }

    @Test fun routeChangeDuringProbeDoesNotCountAsFailure() = runBlocking {
        var route = "wifi"
        val scan = Scanner(ScanLimits(1, 1, 1, 1),
            { source -> SourceLoad(source, 200, sequenceOf(record(1)), 1, "") },
            { batch -> val before = db.maxId(); db.insert(batch); db.idsAfter(before) },
            db::byId, { ServerValidator { route = "4g"; CheckResult(Outcome.FAILURE) } },
            { server, result -> db.record(server.id, result) }, {}, networkStamp = { route })
        scan.run(listOf(Source("s", "s", "https://example.com/1")))
        assertEquals(1, scan.snapshot().inconclusive)
        assertEquals(0, db.page(Category.ALL).single().failureStreak)
    }

    @Test fun remainingIncludesEveryIntermediateQueue() {
        val p = ScanProgress(running = true, planned = 10004, checked = 1585, queued = 8131, active = 40)
        assertEquals(8419, p.remaining)
        assertEquals(8418, p.copy(skipped = 1).remaining)
    }

    @Test fun sourcesAreCheckedInTurns() {
        val ids = RoundRobinIds()
        ids.add("a", listOf(1, 2, 3)); ids.add("b", listOf(10, 11)); ids.add("c", listOf(20))
        assertEquals(listOf(1L, 10L, 20L, 2L, 11L, 3L), generateSequence { ids.next() }.toList())
    }

    /** Отсеянные на TCP-этапе не доходят до полной проверки, а прошедшие не подключаются по TCP повторно. */
    @Test fun tcpQueueSiftsBeforeFullCheck() = runBlocking {
        val full = AtomicInteger(); val repeated = AtomicInteger()
        val sieving = AtomicInteger(); val sievePeak = AtomicInteger()
        val validator = object : ServerValidator {
            override suspend fun precheck(server: ServerRecord): CheckResult? {
                sievePeak.accumulateAndGet(sieving.incrementAndGet(), ::maxOf); delay(5); sieving.decrementAndGet()
                return if (server.host.substringAfterLast('.').toInt() % 2 == 0) null else CheckResult(Outcome.FAILURE, reason = "TCP-порт недоступен")
            }
            override suspend fun check(server: ServerRecord): CheckResult { repeated.incrementAndGet(); return CheckResult(Outcome.SUCCESS, 1) }
            override suspend fun checkPrechecked(server: ServerRecord): CheckResult { full.incrementAndGet(); return CheckResult(Outcome.SUCCESS, 10, https = true) }
        }
        val scanner = scanner(validator, ScanLimits(1, 2, 1, 1, queue = 4, batch = 5, tcp = 6), 100)
        kotlinx.coroutines.withTimeout(60_000) { scanner.run(listOf(Source("s", "s", "https://example.com/1"))) }
        assertEquals(100, scanner.snapshot().checked); assertEquals(50, scanner.snapshot().working)
        assertEquals(50, full.get()); assertEquals(0, repeated.get())
        assertTrue("tcp peak ${sievePeak.get()}", sievePeak.get() in 3..6)
        assertEquals(0, scanner.snapshot(false).queued)
    }

    @Test fun legacySettingsMigrateOnceWithoutOverridingUserValues() {
        db.putSetting("scan.custom.xray", "3")
        val legacy = mapOf<String, Any?>("timeout" to 1000, "pthreads" to 40, "xthreads" to 12, "tls" to false, "sources" to "https://example.com/?token=secret", "query" to "q")
        assertEquals(4, Migration.migrateSettings(db, legacy))
        assertEquals("4000", db.setting("scan.timeout")); assertEquals("40", db.setting("scan.custom.proxy"))
        assertEquals("3", db.setting("scan.custom.xray")); assertEquals("false", db.setting("legacy.keyhub.tls"))
        assertEquals("1000", db.setting("legacy.keyhub.timeout"))
        assertNull(db.setting("legacy.keyhub.sources")); assertNull(db.setting("legacy.keyhub.query"))
        assertEquals(0, Migration.migrateSettings(db, mapOf("timeout" to 8000)))
        assertEquals("4000", db.setting("scan.timeout"))
    }

    @Test fun validatorErrorsBecomeInconclusive() = runBlocking {
        val scanner = scanner({ error("движок упал") }, ScanLimits(1, 2, 1, 1), 5)
        scanner.run(listOf(Source("s", "s", "https://example.com/1")))
        assertEquals(5, scanner.snapshot().inconclusive); assertEquals(0, db.count(Category.DEAD))
    }
}
