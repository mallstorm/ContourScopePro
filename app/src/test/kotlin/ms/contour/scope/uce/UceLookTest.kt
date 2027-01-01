package ms.contour.scope.uce

import android.app.Application
import android.content.pm.ApplicationInfo
import android.graphics.Bitmap
import android.graphics.Canvas
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import androidx.compose.ui.unit.dp
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import ms.contour.scope.design.AppTheme
import ms.contour.scope.design.ThemePrefs
import java.io.File
import ms.contour.scope.vpn.DeviceAppMode
import ms.contour.scope.vpn.DeviceAppPickerContent
import ms.contour.scope.vpn.DeviceAppScope

/** Гармошка маршрутизации: итоговые строки, разделы приложений, страны и вид экранов (со снимками). */
private const val YELLOW = 3

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class, qualifiers = "w393dp-h700dp-xxhdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class UceLookTest {
    @get:Rule val compose = createEmptyComposeRule()

    private fun record(id: Long, country: String, latency: Long, protocol: Protocol = Protocol.SOCKS5, https: Boolean? = true) =
        ServerRecord(id = id, fingerprint = "f$id", protocol = protocol, host = "198.51.100.$id", port = 1080,
            link = "${protocol.wire}://198.51.100.$id:1080", status = ServerStatus.VERIFIED, country = country, latencyMs = latency, https = https)

    private val servers = listOf(record(1, "DE", 240), record(2, "US", 690), record(3, "NL", 1200, Protocol.VLESS, null),
        record(4, "FR", 310), record(5, "SE", 2100), record(6, "US", 450)).associateBy { it.id }

    private fun screen(name: String, theme: Int, content: @Composable () -> Unit, check: () -> Unit) {
        val context = ApplicationProvider.getApplicationContext<Application>()
        val (previousHue, previousShade) = ThemePrefs.hue to ThemePrefs.shade
        ThemePrefs.setHue(context, if (theme == YELLOW) ThemePrefs.HUE_DEFAULT else ThemePrefs.HUE_TEAL)
        ThemePrefs.setShade(context, if (theme == 2) 0f else 1f)
        val controller = Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        try {
            val activity = controller.get()
            activity.setContent { AppTheme(shade = if (theme == 2) 0f else 1f) { Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) { content() } } }
            compose.waitForIdle()
            try {
                check()
            } finally {
                // Preserve actual rendering on a failing layout assertion too.
                System.getProperty("contour.ui.snapshots")?.let { directory ->
                    val file = File(directory, "$name.png").apply { parentFile?.mkdirs() }
                    compose.runOnIdle {
                        val view = activity.window.decorView
                        val bitmap = Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)
                        view.draw(Canvas(bitmap))
                        file.outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
                        bitmap.recycle()
                    }
                }
            }
        } finally {
            ThemePrefs.setHue(context, previousHue); ThemePrefs.setShade(context, previousShade)
            controller.pause().stop().destroy()
        }
    }

    @Test fun collapsedCardTellsTheRouteAndItsTrouble() {
        val card = AppRoute("a", "A", 1, reserve = listOf(2, 3))
        assertEquals("DE · SOCKS5 · 240 мс · ещё 2" to CardTone.IDLE,
            cardSummary(card, servers[1L], null, false).let { it.first.substringAfter(' ') to it.second })
        assertEquals(CardTone.GOOD, cardSummary(card, servers[1L], CardHealth(1, true, "ок"), false).second)
        assertEquals("Не отвечает" to CardTone.BAD, cardSummary(card, servers[1L], CardHealth(1, false, "нет"), false))
        assertEquals("Выберите сервер" to CardTone.BAD, cardSummary(AppRoute("a", "A"), null, null, false))
        assertEquals("Сервер не годится, выберите другой" to CardTone.BAD, cardSummary(card, record(9, "US", 10, Protocol.HTTP, false), null, false))
        assertEquals(CardTone.WAIT, cardSummary(card, servers[1L], null, true).second)
        assertEquals("Выключение · применить" to CardTone.WAIT, cardSummary(card.copy(enabled = false), servers[1L], null, true))
    }

    @Test fun appsFallIntoUnderstandableGroups() {
        val none = ApplicationInfo.CATEGORY_UNDEFINED
        assertEquals(AppGroup.AI, AppGroups.of("com.openai.chatgpt", none, false))
        assertEquals(AppGroup.AI, AppGroups.of("com.anthropic.claude", ApplicationInfo.CATEGORY_PRODUCTIVITY, false))
        assertEquals(AppGroup.MESSENGERS, AppGroups.of("org.telegram.messenger.web", ApplicationInfo.CATEGORY_SOCIAL, true))
        assertEquals(AppGroup.MEDIA, AppGroups.of("com.google.android.youtube", none, false))
        assertEquals(AppGroup.BROWSERS, AppGroups.of("com.android.chrome", none, false))
        assertEquals(AppGroup.BROWSERS, AppGroups.of("x.y.unknownbrowser", none, true))
        assertEquals(AppGroup.GAMES, AppGroups.of("x.y.game", ApplicationInfo.CATEGORY_GAME, false))
        assertEquals(AppGroup.OTHER, AppGroups.of("x.y.z", none, false))
    }

    @Test fun countriesAreCountedOnlyForServersAppsCanUse() {
        val db = UceDatabase(ApplicationProvider.getApplicationContext(), AesCipher(ByteArray(32) { it.toByte() }), null)
        fun add(link: String, country: String, latency: Long, https: Boolean?) {
            val parsed = LinkParser.parse(link, "t", false)!!
            db.insert(listOf(parsed))
            db.record(db.idOf(parsed.fingerprint)!!, CheckResult(Outcome.SUCCESS, latency, https = https, country = country))
        }
        add("socks5://11.0.0.1:1080", "DE", 500, true)
        add("socks5://11.0.0.2:1080", "DE", 200, true)
        add("socks5://11.0.0.3:1080", "US", 100, true)
        add("http://11.0.0.4:80", "US", 10, false)
        add("socks5://11.0.0.5:1080", "", 50, true)
        assertEquals("серверы без страны стоят по своей задержке, а не в конце",
            listOf(CountryCount("", 1, 50), CountryCount("US", 1, 100), CountryCount("DE", 2, 200)),
            db.countries(Category.WORKING, sort = SortOrder.LATENCY, forApps = true))
        assertEquals(listOf("11.0.0.2", "11.0.0.1"), db.page(Category.WORKING, sort = SortOrder.LATENCY, forApps = true, country = "DE").map { it.host })
        assertEquals(listOf("11.0.0.5"), db.page(Category.WORKING, forApps = true, country = "").map { it.host })
        db.close()
    }

    private val cards = listOf(
        AppRoute("org.telegram.messenger", "Telegram", 1, reserve = listOf(2, 3, 4, 5), rotateMinutes = 30, record = true),
        AppRoute("com.google.android.youtube", "YouTube", 6, extra = listOf(AppRef("org.thunderdog.challegram", "Telegram X"),
            AppRef("com.instagram.android", "Instagram"), AppRef("com.discord", "Discord"), AppRef("com.vkontakte.android", "VK"),
            AppRef("com.spotify.music", "Spotify"))),
        AppRoute("com.android.chrome", "Chrome", AppRoutes.DIRECT),
        AppRoute("com.openai.chatgpt", "ChatGPT"))

    @Composable
    private fun CardsScreen(open: String) {
        Column(Modifier.fillMaxSize().padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            RoutesHero("Маршруты · Выключены", "Каждому приложению свой путь. Приложения без карточки идут как обычно", running = false, healthy = false,
                alarm = false, primary = "Включить", primaryEnabled = true, onPrimary = {}, onStop = {}, onRecords = {}, menu = {})
            cards.forEach { card ->
                AppCardView(card, servers, live = null, pending = false, open = card.pkg == open,
                    onToggle = {}, onEnabled = {}, onDelete = {}, onServers = {}, onDirect = {}, onSmartDns = {},
                    onRecord = {}, onDecrypt = {}, onSites = {}, checkTitle = "Проверить", onCheck = {}, onReturnPrimary = null)
            }
        }
    }

    @Test fun cardsOpenOneAtATime() {
        screen("cards-closed", 1, { CardsScreen("") }) {
            compose.onNodeWithText("Telegram").assertIsDisplayed()
            compose.onNodeWithText("Выберите сервер").assertIsDisplayed()
            compose.onNodeWithText("Изменить серверы").assertDoesNotExist()
        }
        screen("cards-group-yellow", YELLOW, { CardsScreen("com.google.android.youtube") }) {
            compose.onNodeWithText("YouTube +5").assertIsDisplayed()
            compose.onNodeWithText("Instagram").assertExists()
        }
        screen("cards-smart-dns", 2, { CardsScreen("com.android.chrome") }) {
            compose.onNodeWithText("Напрямую").assertExists()
            compose.onNodeWithContentDescription("Основной DNS").assertExists()
            compose.onNodeWithText("Smart DNS").assertExists()
        }
        for ((suffix, theme) in listOf("yellow" to YELLOW, "dark" to 2)) screen("cards-open-$suffix", theme, { CardsScreen("org.telegram.messenger") }) {
            compose.onNodeWithText("Изменить серверы").assertExists()
            compose.onNodeWithText("Smart DNS").assertDoesNotExist()
            compose.onNodeWithText("Все 5").assertExists()
        }
    }

    @Test fun compactRouteChipsFitOneLineAndKeepTheirActions() {
        val direct = cards[2].copy(smartDns = AppSmartDns("geodema", listOf("example.com")))
        val route = mutableStateOf(direct)
        val dpi = mutableStateOf(DpiCardStatus(1080, 1080, ms.contour.scope.dpi.DpiPhase.RUNNING))
        var dpiClicks = 0
        var warpClicks = 0
        var dnsClicks = 0
        var smartClicks = 0
        screen("cards-compact-route-chips", 2, {
            Column(Modifier.width(340.dp).testTag("route-card-test")) {
                AppCardView(route.value, servers, live = null, pending = false, open = true,
                    onToggle = {}, onEnabled = {}, onDelete = {}, onServers = {},
                    onDirect = { dnsClicks++; route.value = route.value.copy(smartDns = null) },
                    onSmartDns = { smartClicks++; route.value = direct }, onRecord = {}, onDecrypt = {},
                    onSites = {}, checkTitle = "Проверить", onCheck = null, onReturnPrimary = null,
                    dpi = dpi.value, onCloudWarp = { warpClicks++ }, onLocalDpi = { dpiClicks++ })
            }
        }) {
            val labels = listOf("Локальный DPI", "Cloudflare WARP", "Основной DNS", "Smart DNS")
            val bounds = labels.map { label ->
                compose.onNodeWithContentDescription(label).assertIsDisplayed().fetchSemanticsNode().boundsInRoot
            }
            assertTrue("single row: $bounds", bounds.all { kotlin.math.abs(it.center.y - bounds.first().center.y) < 1f })
            assertTrue("ordered without overlap: $bounds", bounds.zipWithNext().all { (a, b) -> a.right <= b.left })
            val row = compose.onNodeWithTag("route-mode-row").fetchSemanticsNode().boundsInRoot
            val card = compose.onNodeWithTag("route-card-test").fetchSemanticsNode().boundsInRoot
            assertTrue("full left edge: $row / $bounds", kotlin.math.abs(row.left - bounds.first().left) <= 2f)
            assertTrue("full right edge: $row / $bounds", kotlin.math.abs(row.right - bounds.last().right) <= 2f)
            assertTrue("row matches padded card width: $row / $card", kotlin.math.abs(row.width - card.width * (316f/340f)) <= 3f)
            val mainDns = listOf("Основной DNS", "Осн. DNS", "DNS").single { label ->
                compose.onAllNodesWithText(label, useUnmergedTree = true).fetchSemanticsNodes().isNotEmpty()
            }
            for (label in listOf("Лок. DPI", "CF WARP", mainDns, "Smart DNS")) {
                val layouts = mutableListOf<TextLayoutResult>()
                compose.onNodeWithText(label, useUnmergedTree = true).assertIsDisplayed()
                    .performSemanticsAction(SemanticsActions.GetTextLayoutResult) { action -> assertTrue(action(layouts)) }
                val layout = layouts.single()
                assertTrue("unbroken label: $label; size=${layout.size}; paragraph=${layout.multiParagraph.width}x${layout.multiParagraph.height}; constraints=${layout.layoutInput.constraints}; lines=${layout.lineCount}; widthOverflow=${layout.didOverflowWidth}; heightOverflow=${layout.didOverflowHeight}", layout.lineCount == 1 && !layout.hasVisualOverflow)
            }
            compose.onNodeWithText("Smart DNS").assertIsSelected()
            compose.onNodeWithContentDescription("Основной DNS").performClick().assertIsSelected()
            compose.onNodeWithContentDescription("Smart DNS").performClick().assertIsSelected()
            compose.onNodeWithContentDescription("Локальный DPI").assertIsEnabled().performClick()
            compose.onNodeWithContentDescription("Cloudflare WARP").performClick()
            assertEquals(listOf(1, 1, 1, 1), listOf(dpiClicks, warpClicks, dnsClicks, smartClicks))
            compose.runOnIdle { dpi.value = DpiCardStatus(1080) }
            compose.onNodeWithContentDescription("Локальный DPI").assertIsNotEnabled()
            compose.runOnIdle { route.value = cards[0] }
            compose.onNodeWithContentDescription("Локальный DPI").assertExists()
            compose.onNodeWithContentDescription("Cloudflare WARP").assertExists()
            compose.onNodeWithContentDescription("Основной DNS").assertDoesNotExist()
            compose.onNodeWithText("Smart DNS").assertDoesNotExist()
            compose.runOnIdle { route.value = direct }
        }
    }

    @Test fun wideRouteCardUsesFullMainDnsLabel() {
        val card = cards[2].copy(smartDns = AppSmartDns("geodema", listOf("example.com")))
        screen("cards-wide-route-chips", 2, {
            Column(Modifier.width(369.dp)) {
                AppCardView(card, servers, live = null, pending = false, open = true,
                    onToggle = {}, onEnabled = {}, onDelete = {}, onServers = {}, onDirect = {}, onSmartDns = {},
                    onRecord = {}, onDecrypt = {}, onSites = {}, checkTitle = "Проверить", onCheck = null,
                    onReturnPrimary = null, dpi = DpiCardStatus(1080, 1080, ms.contour.scope.dpi.DpiPhase.RUNNING),
                    onCloudWarp = {}, onLocalDpi = {})
            }
        }) {
            for (label in listOf("Лок. DPI", "CF WARP", "Основной DNS", "Smart DNS")) {
                val layouts = mutableListOf<TextLayoutResult>()
                compose.onNodeWithText(label, useUnmergedTree = true).assertIsDisplayed()
                    .performSemanticsAction(SemanticsActions.GetTextLayoutResult) { action -> assertTrue(action(layouts)) }
                val layout = layouts.single()
                assertTrue("unbroken wide label: $label; size=${layout.size}; paragraph=${layout.multiParagraph.width}x${layout.multiParagraph.height}; constraints=${layout.layoutInput.constraints}", layout.lineCount == 1 && !layout.hasVisualOverflow)
            }
        }
    }

    @Test fun addingAppsShowsGroupsAndTheOpenOneAsIcons() {
        val apps = listOf(LaunchApp("com.openai.chatgpt", "ChatGPT", AppGroup.AI), LaunchApp("com.android.chrome", "Chrome", AppGroup.BROWSERS),
            LaunchApp("org.mozilla.firefox", "Firefox", AppGroup.BROWSERS), LaunchApp("com.brave.browser", "Brave", AppGroup.BROWSERS),
            LaunchApp("com.opera.browser", "Opera", AppGroup.BROWSERS), LaunchApp("com.yandex.browser", "Яндекс Браузер", AppGroup.BROWSERS),
            LaunchApp("org.telegram.messenger", "Telegram", AppGroup.MESSENGERS), LaunchApp("com.google.android.youtube", "YouTube", AppGroup.MEDIA),
            LaunchApp("x.calc", "Калькулятор", AppGroup.OTHER))
        screen("add-apps-yellow", YELLOW, { AddAppsPanel(apps, { _, _ -> }, Modifier.fillMaxSize().padding(top = 12.dp), startOpen = AppGroup.BROWSERS) }) {
            compose.onNodeWithText("Firefox").assertIsDisplayed()
            compose.onNodeWithText("ChatGPT").assertDoesNotExist()
            compose.onNodeWithText("Отметьте приложения").assertIsNotEnabled()
            compose.onNodeWithText("Firefox").performClick()
            compose.onNodeWithText("Chrome").performClick()
            compose.onNodeWithText("Одной карточкой").assertIsEnabled()
            compose.onNodeWithText("По отдельности: 2").assertIsEnabled()
        }
        screen("add-apps-stack", 1, { AddAppsPanel(apps, { _, _ -> }, Modifier.fillMaxSize().padding(top = 12.dp), startChosen = apps.take(7)) }) {
            compose.onNodeWithText("+3").assertExists()
        }
    }

    private val profileApps = listOf("com.android.chrome" to "Chrome", "org.mozilla.firefox" to "Firefox",
        "org.telegram.messenger" to "Telegram", "com.openai.chatgpt" to "ChatGPT")

    @Test fun profilePickerShowsScopeAndPreviouslySavedPackages() {
        for ((suffix, theme) in listOf("yellow" to YELLOW, "dark" to 2)) {
            screen("profile-apps-$suffix", theme, {
                DeviceAppPickerContent(profileApps,
                    DeviceAppScope(DeviceAppMode.ONLY, setOf("com.android.chrome", "old.package")),
                    true, {}, {}, Modifier.fillMaxSize().padding(top = 12.dp))
            }) {
                compose.onNodeWithText("Только эти").assertIsSelected()
                compose.onNodeWithText("Chrome").assertIsOn()
                compose.onNodeWithText("old.package").assertIsDisplayed()
                compose.onNodeWithText("Сохранено ранее").assertIsDisplayed()
                compose.onNodeWithText("Через VPN: 2").assertIsDisplayed()
            }
        }
    }

    @Test fun profilePickerFiltersByPackageAndRequiresExplicitSave() {
        var saved: DeviceAppScope? = null
        var closed = false
        screen("profile-apps-except", YELLOW, {
            DeviceAppPickerContent(profileApps, DeviceAppScope(DeviceAppMode.ALL, emptySet()), true, { closed = true },
                { saved = it }, Modifier.fillMaxSize().padding(top = 12.dp))
        }) {
            compose.onNodeWithText("Кроме этих").performClick()
            compose.onNodeWithText("Сохранить").assertIsNotEnabled()
            compose.onNode(hasSetTextAction()).performTextInput("mozilla")
            compose.onNodeWithText("Chrome").assertDoesNotExist()
            compose.onNodeWithText("Firefox").performClick().assertIsOn()
            compose.onNodeWithText("Напрямую: 1").assertIsDisplayed()
            assertEquals(null, saved)
            compose.onNodeWithContentDescription("Закрыть панель").performClick()
            assertEquals(true, closed)
            assertEquals(null, saved)
            compose.onNodeWithText("Сохранить").performClick()
            assertEquals(setOf("org.mozilla.firefox") to true, saved?.savedSelection())
        }
    }

    @Test fun profilePickerDisablesEditsWhenSessionTakesTheSlot() {
        screen("profile-apps-active", 2, {
            DeviceAppPickerContent(profileApps, DeviceAppScope(DeviceAppMode.ONLY, setOf("com.android.chrome")),
                false, {}, { error("Нельзя сохранять при активном профиле") }, Modifier.fillMaxSize())
        }) {
            compose.onNodeWithText("Chrome").assertIsNotEnabled()
            compose.onNodeWithText("Все").assertIsNotEnabled()
            compose.onNodeWithText("Сохранить").assertIsNotEnabled()
        }
    }

    @Test fun sourceSwitchThumbAndSemanticsStayTogetherDuringScrollAndRefresh() {
        val sources = mutableStateOf((0 until 30).map {
            Source("s$it", "Source $it", "https://example.com/$it", enabled = true)
        })
        screen("source-switches", 2, {
            LazyColumn(Modifier.fillMaxSize().testTag("source-list")) {
                items(sources.value, key = { it.id }) { source ->
                    SourceTile(source, false, {}, {}, { on ->
                        sources.value = sources.value.map { if (it.id == source.id) it.copy(enabled = on) else it }
                    })
                }
            }
        }) {
            fun check(i: Int, on: Boolean) {
                val toggle = compose.onNodeWithContentDescription("Источник Source $i")
                if (on) toggle.assertIsOn() else toggle.assertIsOff()
                val track = compose.onNodeWithTag("source-track:s$i", useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
                val thumb = compose.onNodeWithTag("source-thumb:s$i", useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
                assertTrue("thumb placement source $i: $thumb / $track",
                    if (on) thumb.center.x > track.center.x else thumb.center.x < track.center.x)
            }
            check(0, true)
            compose.onNodeWithTag("source-list").performScrollToIndex(20)
            check(20, true)
            compose.onNodeWithContentDescription("Источник Source 20").performClick()
            check(20, false)
            compose.runOnIdle {
                // The scanner publishes statistics while this lazy row is active.
                sources.value = sources.value.map { it.copy(checked = 100, working = 4) }
            }
            check(20, false)
            compose.onNodeWithTag("source-list").performScrollToIndex(0)
            check(0, true)
            compose.onNodeWithTag("source-list").performScrollToIndex(20)
            check(20, false)
            compose.onNodeWithContentDescription("Источник Source 20").performClick()
            check(20, true)
        }
    }

    @Test fun libraryShowsOnlyPopulatedModuleAndRemovesItAfterRefresh() {
        val routing = ms.contour.scope.data.DataGroup(ms.contour.scope.data.DataSection.ROUTING,
            links = listOf(ms.contour.scope.data.DataLink("Серверы в каталоге", 42, "keys", RoutingTab.SERVERS),
                ms.contour.scope.data.DataLink("Пустой источник", 0, "keys", RoutingTab.SOURCES)))
        val radio = ms.contour.scope.data.DataGroup(ms.contour.scope.data.DataSection.RADIO,
            links = listOf(ms.contour.scope.data.DataLink("Сессии измерений", 2, "radio", 1)))
        val empty = ms.contour.scope.data.DataGroup(ms.contour.scope.data.DataSection.TV)
        val groups = java.util.concurrent.atomic.AtomicReference(listOf(empty))
        var opened: Pair<String, Int>? = null
        fun waitText(text: String) = compose.waitUntil(5000) {
            compose.onAllNodesWithText(text).fetchSemanticsNodes().isNotEmpty()
        }
        screen("data-dynamic", 2, {
            ms.contour.scope.data.DataLibrary(openRoute = { name, tab -> opened = name to tab }, loader = { groups.get() })
        }) {
            waitText("Сохранённых данных пока нет")
            compose.onNodeWithText("ТВ").assertDoesNotExist()
            compose.onNodeWithText("Отчёты").assertDoesNotExist()
            groups.set(listOf(empty, routing, radio))
            compose.onNodeWithContentDescription("Обновить данные").performClick()
            waitText("Серверы в каталоге")
            compose.onNodeWithText("Пустой источник").assertDoesNotExist()
            compose.onNodeWithText("ТВ").assertDoesNotExist()
            compose.onNodeWithText("42").assertIsDisplayed()
            compose.onNodeWithText("Серверы в каталоге").performClick()
            assertEquals("keys" to RoutingTab.SERVERS, opened)
            compose.onNodeWithText("Радио").performClick()
            waitText("Сессии измерений")
            compose.onNodeWithText("Маршрутизация").performClick()
            waitText("Серверы в каталоге")
            groups.set(listOf(empty, radio))
            compose.onNodeWithContentDescription("Обновить данные").performClick()
            waitText("Сессии измерений")
            compose.onNodeWithText("Маршрутизация").assertDoesNotExist()
        }
    }

    @Test fun ripePanelShowsBgpOriginAndRegisteredOrganizationSeparately() {
        val prefix = "2001:678:724::/48"
        val normalized = requireNotNull(ms.contour.scope.ip.RipeResource.normalize(prefix))
        val details = ms.contour.scope.ip.RipeDetails(normalized, 1000L,
            ms.contour.scope.ip.RipeRouting(prefix, true, "", listOf(ms.contour.scope.ip.RipeOrigin("AS202383", "EL.K.STIL LLC")), false, "2027-01-01T08:00:00"),
            ms.contour.scope.ip.RipeRegistration(prefix, "RIPE", "UA-EUROLIR-20180608", "ORG-AKTE1-RIPE", "EXPRESS CREDIT LLC",
                "UA", "ASSIGNED PI", "2018-06-08", "2021-12-21"), null, emptyList())
        screen("ripe-prefix-details", 2, {
            Column(Modifier.fillMaxSize().padding(12.dp)) {
                ms.contour.scope.ip.RipeDetailsPanel(prefix, "AS202383", loader = { _, _ -> details })
            }
        }) {
            compose.waitUntil(5000) { compose.onAllNodesWithText("Регистрация ресурса · WHOIS").fetchSemanticsNodes().isNotEmpty() }
            compose.onNodeWithText("Маршрутизация · RIPE RIS").assertExists()
            compose.onNodeWithText("AS202383 · EL.K.STIL LLC").assertExists()
            compose.onNodeWithText("EXPRESS CREDIT LLC").assertExists()
            compose.onNodeWithText("ASN DB-IP присутствует в анонсе RIPE RIS").assertExists()
        }
    }

    private object NoEvents : PickerEvents {
        override fun category(value: Category) {}
        override fun sort(value: SortOrder) {}
        override fun search(value: String) {}
        override fun country(code: String) {}
        override fun more() {}
        override fun toggle(id: Long) {}
        override fun makePrimary(id: Long) {}
        override fun rotate(minutes: Int) {}
        override fun reserve(value: Boolean) {}
        override fun anyCountry(value: Boolean) {}
        override fun check() {}
        override fun addOwn(text: String, fallback: Protocol) {}
        override fun otherImport() {}
        override fun save() {}
        override fun cancel() {}
    }

    private val model = PickerModel("Серверы для «Telegram»", false, Category.WORKING, SortOrder.LATENCY, "",
        listOf(CountryCount("DE", 14, 240), CountryCount("US", 2, 450), CountryCount("NL", 1, 1200), CountryCount("", 3, -1)),
        "US", listOf(record(6, "US", 450), record(2, "US", 690)), listOf(1, 6), mapOf(1L to record(1, "DE", 240), 6L to record(6, "US", 450)),
        0, true, false, false)

    @Test fun pickerShowsCountriesAndNumbersTheMarkedServers() {
        screen("picker-yellow", YELLOW, { PickerView(model, NoEvents) }) {
            compose.onNodeWithText("Германия").assertIsDisplayed()
            compose.onNodeWithText("198.51.100.6:1080").assertIsDisplayed()
            compose.onNodeWithText("Отмечено 2 из 10").assertIsDisplayed()
            compose.onNodeWithText("Применить").assertIsEnabled()
        }
        screen("picker-own-light", 1, { PickerView(model.copy(openCountry = null), NoEvents, startOwnOpen = true) }) {
            compose.onNodeWithText("Добавить и отметить").assertIsDisplayed()
            compose.onNodeWithText("Применить").assertIsDisplayed()
        }
        screen("picker-order-dark", 2, { PickerView(model, NoEvents, startTrayOpen = true) }) {
            compose.onNodeWithText("30 мин").assertExists()
            compose.onNodeWithText("Применить").assertIsDisplayed()
        }
    }
}
