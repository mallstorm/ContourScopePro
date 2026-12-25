package ms.contour.scope.anon.browser

import android.app.Activity
import android.app.AlertDialog
import android.app.Application
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.net.http.SslError
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.text.TextUtils
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.webkit.CookieManager
import android.webkit.RenderProcessGoneDetail
import android.webkit.SslErrorHandler
import android.webkit.ServiceWorkerController
import android.webkit.WebChromeClient
import android.webkit.WebResourceError
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.webkit.ProxyConfig
import androidx.webkit.ProxyController
import androidx.webkit.WebViewFeature
import java.io.ByteArrayInputStream
import java.util.concurrent.Executors

class WebBrowserActivity : LocalBrowserActivity("web", "webbrowser")
class TorBrowserActivity : LocalBrowserActivity("tor", "torbrowser")
class I2pBrowserActivity : LocalBrowserActivity("i2p", "i2pbrowser")

/** Chrome-like local chrome; the browser process can only load via its selected gateway. */
abstract class LocalBrowserActivity(modeId: String, private val suffix: String) : Activity() {
    private val mode = checkNotNull(LocalBrowserMode.entries.firstOrNull { it.id == modeId })
    private val network get() = when (mode) {
        LocalBrowserMode.WEB -> "Веб"
        LocalBrowserMode.TOR -> "Tor"
        LocalBrowserMode.I2P -> "I2P"
    }
    private val privateMode get() = mode != LocalBrowserMode.WEB
    private val scheduler = Handler(Looper.getMainLooper())
    private val runner = Executors.newSingleThreadExecutor()
    private val tabs = mutableListOf<Tab>()
    private var selected = 0
    private var active = false
    private var foregroundEpoch = 0
    private var capable = false
    private var pendingRequest = false
    private var startRequested = true
    private var installedPort = 0
    private var desiredPort = 0
    private var installingProxy = false
    private var proxyConfirmed = false
    private var routeText = ""
    // Read by WebViewClient intercept callbacks on worker threads.
    @Volatile private var networkEnabled = false

    private lateinit var root: LinearLayout
    private lateinit var omnibox: EditText
    private lateinit var stateLabel: TextView
    private lateinit var content: FrameLayout
    private lateinit var progress: ProgressBar
    private lateinit var backButton: Button
    private lateinit var forwardButton: Button
    private lateinit var countButton: Button
    private lateinit var retryButton: Button

    private class Tab(var view: WebView? = null, var address: String = "", var awaiting: String? = null,
                      var title: String = "", var detail: String? = null, var progress: Int = 0)

    private val dark get() = (resources.configuration.uiMode and 0x30) == 0x20
    private val backgroundColor get() = if (dark) Color.rgb(19, 26, 28) else Color.rgb(240, 246, 245)
    private val foregroundColor get() = if (dark) Color.rgb(226, 238, 235) else Color.rgb(18, 41, 37)
    private val fieldColor get() = if (dark) Color.rgb(36, 57, 55) else Color.rgb(216, 233, 229)
    private val poll = object : Runnable {
        override fun run() {
            if (!active || !capable) return
            requestRoute()
            scheduler.postDelayed(this, 1_250)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (privateMode) window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        buildToolbar()
        capable = initializeBrowser()
        addTab(false)
        routeText = if (capable) "Проверка маршрута…" else "Изолированный прокси недоступен. Страницы заблокированы"
        showHome()
        receiveAddress(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        receiveAddress(intent)
    }

    private fun receiveAddress(intent: Intent?) {
        if (intent?.hasExtra(EXTRA_URL) == true) {
            val input = intent.getStringExtra(EXTRA_URL).orEmpty()
            intent.removeExtra(EXTRA_URL)
            if (input.isNotEmpty()) go(input)
        }
    }

    private fun initializeBrowser(): Boolean {
        if (Application.getProcessName() != "$packageName:$suffix") return false
        return runCatching {
            if (!profileInitialized) {
                WebView.setDataDirectorySuffix(suffix)
                if (privateMode) {
                    // This setting is process-wide; it must only be applied inside the private profile.
                    ServiceWorkerController.getInstance().serviceWorkerWebSettings.apply {
                        blockNetworkLoads = true
                        allowContentAccess = false
                        allowFileAccess = false
                    }
                    CookieManager.getInstance().setAcceptCookie(false)
                }
                profileInitialized = true
            }
            WebViewFeature.isFeatureSupported(WebViewFeature.PROXY_OVERRIDE)
        }.getOrDefault(false)
    }

    override fun onStart() {
        super.onStart()
        active = true
        foregroundEpoch++
        // Every foreground entry waits for a new route result before enabling WebView.
        proxyConfirmed = false
        desiredPort = 0
        setNetwork(false)
        scheduler.removeCallbacks(poll)
        scheduler.post(poll)
    }

    override fun onStop() {
        active = false
        desiredPort = 0
        proxyConfirmed = false
        scheduler.removeCallbacks(poll)
        setNetwork(false)
        tabs.forEach { it.view?.onPause() }
        super.onStop()
    }

    override fun onDestroy() {
        active = false
        setNetwork(false)
        scheduler.removeCallbacksAndMessages(null)
        runner.shutdownNow()
        tabs.forEach(::destroyTab)
        tabs.clear()
        // Never clear the process-wide override: a stale gateway is safer than direct egress.
        super.onDestroy()
    }

    private fun requestRoute() {
        if (pendingRequest || !active || !capable) return
        val epoch = foregroundEpoch
        val start = startRequested
        startRequested = false
        pendingRequest = true
        runner.execute {
            val result = runCatching {
                val input = Bundle().apply { putBoolean("start", start) }
                contentResolver.call(Uri.parse("content://$packageName.browser.routes"), "route", mode.id, input)
            }.getOrNull()
            scheduler.post {
                pendingRequest = false
                if (!active || isDestroyed || epoch != foregroundEpoch) return@post
                val port = result?.getInt("port", 0) ?: 0
                val ready = result?.getBoolean("ready", false) == true
                routeText = result?.getString("status")?.take(180) ?: "Нет связи со службой маршрутов"
                val nextPort = if (ready && port in 1024..65535) port else 0
                desiredPort = nextPort
                if (nextPort == 0) setNetwork(false)
                else if (installedPort != nextPort || !proxyConfirmed) {
                    setNetwork(false)
                    installProxy()
                } else activateRoute()
                renderState()
            }
        }
    }

    private fun installProxy() {
        if (installingProxy || !active || desiredPort <= 0) return
        val newPort = desiredPort
        installingProxy = true
        try {
            val rules = ProxyConfig.Builder()
                .addProxyRule("http://127.0.0.1:$newPort")
                .removeImplicitRules()
                .build()
            ProxyController.getInstance().setProxyOverride(rules, { task -> scheduler.post(task) }) {
                installingProxy = false
                installedPort = newPort
                proxyConfirmed = active && desiredPort == newPort
                if (proxyConfirmed && !isDestroyed) activateRoute()
                else if (active && desiredPort > 0) installProxy()
            }
        } catch (_: Exception) {
            installingProxy = false
            capable = false
            setNetwork(false)
            routeText = "WebView не подтвердил обязательный прокси; загрузка остановлена"
            renderState()
        }
    }

    private fun activateRoute() {
        if (!active || !proxyConfirmed || installingProxy || desiredPort != installedPort || desiredPort == 0) return
        setNetwork(true)
        val current = tabs.getOrNull(selected) ?: return
        current.view?.onResume()
        loadAwaiting(current)
        renderState()
    }

    private fun setNetwork(enabled: Boolean) {
        if (networkEnabled == enabled) return
        networkEnabled = enabled
        tabs.forEach { tab ->
            tab.view?.let { view ->
                if (!enabled) view.stopLoading()
                view.settings.blockNetworkLoads = !enabled
            }
        }
    }

    private fun retryRoute() {
        if (!capable) return
        startRequested = true
        tabs.getOrNull(selected)?.let { tab ->
            if (tab.address.isNotBlank()) tab.awaiting = tab.address
            tab.detail = null
        }
        routeText = "Проверка маршрута…"
        setNetwork(false)
        proxyConfirmed = false
        renderState()
        requestRoute()
    }

    private fun createView(tab: Tab): WebView? {
        check(networkEnabled)
        return runCatching {
            WebView(this).apply {
                settings.apply {
                    blockNetworkLoads = !networkEnabled
                    javaScriptEnabled = !privateMode
                    domStorageEnabled = !privateMode
                    safeBrowsingEnabled = !privateMode
                    allowFileAccess = false
                    allowContentAccess = false
                    mixedContentMode = android.webkit.WebSettings.MIXED_CONTENT_NEVER_ALLOW
                    javaScriptCanOpenWindowsAutomatically = false
                    setSupportMultipleWindows(false)
                    setGeolocationEnabled(false)
                    mediaPlaybackRequiresUserGesture = true
                    useWideViewPort = true
                    loadWithOverviewMode = true
                    builtInZoomControls = true
                    displayZoomControls = false
                }
                CookieManager.getInstance().setAcceptThirdPartyCookies(this, false)
                importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS
                webViewClient = clientFor(tab)
                webChromeClient = object : WebChromeClient() {
                    override fun onProgressChanged(view: WebView, newProgress: Int) {
                        tab.progress = newProgress
                        if (current() === tab) renderState()
                    }
                    override fun onReceivedTitle(view: WebView, title: String?) { tab.title = title.orEmpty().take(100) }
                    override fun onPermissionRequest(request: android.webkit.PermissionRequest) = request.deny()
                }
                setDownloadListener { _, _, _, _, _ ->
                    tab.detail = "Скачивание файлов в этом браузере отключено"
                    if (current() === tab) renderState()
                }
            }
        }.getOrNull()
    }

    private fun clientFor(tab: Tab): WebViewClient = object : WebViewClient() {
        override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
            val address = BrowserAddress.parse(request.url.toString())
            if (address != null && mode.allows(address.host) && networkEnabled) return false
            if (request.isForMainFrame && current() === tab) {
                if (address != null && !mode.allows(address.host)) offerMode(address)
                else { tab.detail = "Переход заблокирован"; renderState() }
            }
            return true
        }

        override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse? {
            val parsed = BrowserAddress.parse(request.url.toString())
            if (networkEnabled && parsed != null && mode.allows(parsed.host)) return null
            return WebResourceResponse("text/plain", "UTF-8", 403, "Blocked", emptyMap(),
                ByteArrayInputStream(ByteArray(0)))
        }

        override fun onPageStarted(view: WebView, url: String, favicon: android.graphics.Bitmap?) {
            val parsed = BrowserAddress.parse(url)
            if (!networkEnabled || parsed == null || !mode.allows(parsed.host)) {
                view.stopLoading()
                return
            }
            tab.address = parsed.url
            tab.detail = null
            if (current() === tab) updateChrome()
        }

        override fun onPageFinished(view: WebView, url: String) {
            if (current() === tab) updateChrome()
        }

        override fun onReceivedHttpError(view: WebView, request: WebResourceRequest, response: WebResourceResponse) {
            if (request.isForMainFrame) {
                tab.detail = "HTTP ${response.statusCode}"
                if (current() === tab) renderState()
            }
        }

        override fun onReceivedSslError(view: WebView, handler: SslErrorHandler, error: SslError) {
            handler.cancel()
            tab.detail = "Сертификат HTTPS не прошёл проверку"
            if (current() === tab) renderState()
        }

        override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
            if (request.isForMainFrame && tab.detail == null) {
                tab.detail = if (networkEnabled) "Страница недоступна через $network" else "Маршрут недоступен"
                if (current() === tab) renderState()
            }
        }

        override fun onReceivedHttpAuthRequest(view: WebView, handler: android.webkit.HttpAuthHandler, host: String, realm: String) {
            handler.cancel()
            tab.detail = "Вход HTTP Basic в браузере отключён"
            if (current() === tab) renderState()
        }

        override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
            if (tab.view === view) {
                destroyTab(tab)
                tab.detail = "Процесс страницы завершился. Откройте её снова"
                if (current() === tab) { showHome(); updateChrome() }
            }
            return true
        }
    }

    private fun go(input: String) {
        val tab = current() ?: return
        val address = BrowserAddress.parse(input, search = !privateMode)
        if (address == null) {
            omnibox.error = if (privateMode) "Введите адрес HTTP или HTTPS" else "Введите адрес HTTP, HTTPS или поисковую фразу"
            return
        }
        if (!mode.allows(address.host)) { offerMode(address); return }
        omnibox.clearFocus()
        (getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager)?.hideSoftInputFromWindow(omnibox.windowToken, 0)
        tab.address = address.url
        tab.awaiting = address.url
        tab.detail = null
        updateChrome()
        if (networkEnabled) loadAwaiting(tab)
        else renderState()
    }

    private fun loadAwaiting(tab: Tab) {
        val url = tab.awaiting ?: return
        if (!networkEnabled || current() !== tab) return
        val view = tab.view ?: createView(tab)?.also { tab.view = it } ?: run {
            tab.detail = "WebView не удалось открыть"
            renderState()
            return
        }
        tab.awaiting = null
        attachTab(tab)
        view.loadUrl(url)
    }

    private fun offerMode(address: BrowserAddress) {
        val kind = address.modeHint ?: "web"
        val label = when (kind) { "tor" -> "Tor"; "i2p" -> "I2P"; else -> "Веб" }
        if (isFinishing || isDestroyed) return
        AlertDialog.Builder(this).setTitle("Открыть в режиме $label?")
            .setMessage("Этот сайт не загружается в режиме $network. Адрес не был отправлен в неподходящую сеть.")
            .setPositiveButton("Открыть в $label") { _, _ -> switchMode(kind, address.url) }
            .setNegativeButton("Отмена", null).show()
    }

    private fun switchMode(id: String, url: String? = null) {
        if (id == mode.id) return
        val target = when (id) {
            "tor" -> TorBrowserActivity::class.java
            "i2p" -> I2pBrowserActivity::class.java
            else -> WebBrowserActivity::class.java
        }
        startActivity(Intent(this, target).apply { url?.let { putExtra(EXTRA_URL, it) } })
    }

    private fun current(): Tab? = tabs.getOrNull(selected)

    private fun addTab(edit: Boolean) {
        if (tabs.size == MAX_TABS) {
            Toast.makeText(this, "Можно открыть до $MAX_TABS вкладок", Toast.LENGTH_SHORT).show()
            return
        }
        tabs += Tab()
        selectTab(tabs.lastIndex)
        if (edit) focusAddress()
    }

    private fun selectTab(index: Int) {
        if (index !in tabs.indices) return
        current()?.view?.onPause()
        selected = index
        val tab = tabs[index]
        if (tab.view == null) showHome() else attachTab(tab)
        if (networkEnabled) {
            tab.view?.onResume()
            loadAwaiting(tab)
        }
        updateChrome()
    }

    private fun destroyTab(tab: Tab) {
        tab.view?.let { view ->
            if (view.parent === content) content.removeView(view)
            view.stopLoading()
            view.destroy()
        }
        tab.view = null
    }

    private fun dismissTab(index: Int) {
        if (index !in tabs.indices) return
        val oldSelected = selected
        destroyTab(tabs.removeAt(index))
        if (tabs.isEmpty()) { addTab(false); return }
        selectTab((if (index < oldSelected) oldSelected - 1 else oldSelected).coerceIn(tabs.indices))
    }

    private fun attachTab(tab: Tab) {
        val view = tab.view ?: return
        if (view.parent !== content) {
            content.removeAllViews()
            content.addView(view, FrameLayout.LayoutParams(-1, -1))
        }
        updateChrome()
    }

    private fun showHome() {
        content.removeAllViews()
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setPadding(px(22), px(18), px(22), px(18))
            addView(text("Контур · $network", 25f).apply {
                gravity = Gravity.CENTER
                setTypeface(null, Typeface.BOLD)
            })
            val description = when (mode) {
                LocalBrowserMode.TOR -> "Обычные сайты и .onion через Tor. JavaScript отключён. Это не официальный Tor Browser."
                LocalBrowserMode.I2P -> "Только адреса .i2p через встроенный I2P. JavaScript отключён."
                LocalBrowserMode.WEB -> "Обычные сайты через системную сеть Android. Tor и I2P открываются в отдельных режимах."
            }
            addView(text(description, 15f).apply {
                gravity = Gravity.CENTER
                setPadding(0, px(10), 0, px(18))
            })
            addView(Button(context).apply { text = "Ввести адрес"; isAllCaps = false; setOnClickListener { focusAddress() } })
        }
        content.addView(card, FrameLayout.LayoutParams(-1, -1))
    }

    private fun showTabs() {
        val list = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(px(16), px(6), px(16), px(8)) }
        val panel = ScrollView(this).apply { addView(list) }
        val dialog = AlertDialog.Builder(this).setTitle("Вкладки · $network").setView(panel)
            .setPositiveButton("Новая вкладка") { _, _ -> addTab(true) }.setNegativeButton("Готово", null).create()
        for ((i, tab) in tabs.withIndex()) {
            val row = LinearLayout(this).apply { gravity = Gravity.CENTER_VERTICAL }
            row.addView(Button(this).apply {
                val short = tab.title.ifBlank { tab.address.ifBlank { "Новая вкладка" } }
                text = if (i == selected) "✓  $short" else short
                isAllCaps = false
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
                setOnClickListener { dialog.dismiss(); selectTab(i) }
            }, LinearLayout.LayoutParams(0, -2, 1f))
            row.addView(button("×", "Закрыть вкладку ${i + 1}") {
                dialog.dismiss()
                dismissTab(i)
            }, LinearLayout.LayoutParams(px(44), px(48)))
            list.addView(row, LinearLayout.LayoutParams(-1, -2))
        }
        dialog.show()
    }

    private fun showModes() {
        AlertDialog.Builder(this).setTitle("Сеть браузера")
            .setSingleChoiceItems(arrayOf("Веб · системная сеть", "Tor · .onion и обычные сайты", "I2P · только .i2p"), mode.ordinal) { dialog, index ->
                dialog.dismiss(); switchMode(LocalBrowserMode.entries[index].id)
            }.setNegativeButton("Отмена", null).show()
    }

    private fun showMenu() {
        val entries = mutableListOf("Новая вкладка", "Вкладки", "Переключить сеть", "Переподключить маршрут", "Закрыть окно")
        if (mode == LocalBrowserMode.WEB) entries += "Открыть в Chrome / внешнем браузере"
        if (mode == LocalBrowserMode.TOR) entries += "Открыть в Tor Browser"
        AlertDialog.Builder(this).setTitle("Браузер · $network")
            .setItems(entries.toTypedArray()) { _, choice ->
                when (choice) { 0 -> addTab(true); 1 -> showTabs(); 2 -> showModes(); 3 -> retryRoute(); 4 -> finish(); 5 -> if (mode == LocalBrowserMode.TOR) openExternalTor() else openExternalWeb() }
            }.show()
    }

    private fun openExternalWeb() {
        if (mode != LocalBrowserMode.WEB) return
        val address = BrowserAddress.parse(current()?.address.orEmpty())
        if (address == null || address.modeHint != null) {
            Toast.makeText(this, "Введи адрес обычного сайта", Toast.LENGTH_SHORT).show()
            return
        }
        AlertDialog.Builder(this).setTitle("Внешний браузер")
            .setMessage("Chrome использует собственную карточку маршрутизации Контура (если она включена). Маршрут встроенного браузера и анонимные сети не переносятся автоматически.")
            .setNegativeButton("Отмена", null)
            .setPositiveButton("Открыть") { _, _ ->
                val target = Uri.parse(address.url)
                val opened = runCatching { startActivity(Intent(Intent.ACTION_VIEW, target).setPackage("com.android.chrome")) }.isSuccess
                if (!opened) runCatching { startActivity(Intent.createChooser(Intent(Intent.ACTION_VIEW, target), "Внешний браузер")) }
                    .onFailure { Toast.makeText(this, "Внешний браузер не найден", Toast.LENGTH_SHORT).show() }
            }.show()
    }

    private fun openExternalTor() {
        if (mode != LocalBrowserMode.TOR) return
        val address = BrowserAddress.parse(current()?.address.orEmpty())
        if (address == null || address.modeHint == "i2p") return
        AlertDialog.Builder(this).setTitle("Официальный Tor Browser")
            .setMessage("Адрес будет передан только официальному Tor Browser. Он устанавливает собственное Tor-соединение; вкладки, cookies и маршрут Контура не передаются.")
            .setNegativeButton("Отмена", null)
            .setPositiveButton("Открыть") { _, _ ->
                runCatching {
                    startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(address.url)).setPackage("org.torproject.torbrowser"))
                }.onFailure {
                    Toast.makeText(this, "Tor Browser не установлен или недоступен. Страница осталась в Контуре.", Toast.LENGTH_LONG).show()
                }
            }.show()
    }

    private fun focusAddress() {
        omnibox.requestFocus()
        omnibox.selectAll()
        (getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager)?.showSoftInput(omnibox, InputMethodManager.SHOW_IMPLICIT)
    }

    private fun updateChrome() {
        val tab = current()
        val address = tab?.address.orEmpty()
        if (!omnibox.hasFocus() && omnibox.text.toString() != address) omnibox.setText(address)
        backButton.isEnabled = networkEnabled && tab?.view?.canGoBack() == true
        forwardButton.isEnabled = networkEnabled && tab?.view?.canGoForward() == true
        countButton.text = tabs.size.toString()
        renderState()
    }

    private fun renderState() {
        val tab = current()
        val route = if (networkEnabled) "$network · маршрут готов" else "$network · ${routeText.ifBlank { "маршрут не готов" }}"
        val waiting = if (!networkEnabled && tab?.awaiting != null) " · вкладка ждёт подключения" else ""
        val js = if (privateMode) " · без JavaScript" else ""
        val text = tab?.detail?.let { "$route · $it$js" } ?: "$route$waiting$js"
        if (stateLabel.text.toString() != text) stateLabel.text = text
        val value = tab?.progress ?: 0
        progress.progress = value
        progress.visibility = if (networkEnabled && value in 1..99) View.VISIBLE else View.INVISIBLE
        retryButton.isEnabled = capable
        backButton.isEnabled = networkEnabled && tab?.view?.canGoBack() == true
        forwardButton.isEnabled = networkEnabled && tab?.view?.canGoForward() == true
    }

    private fun buildToolbar() {
        root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(backgroundColor)
            isFocusableInTouchMode = true
        }
        val header = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(5), 0, px(5), 0)
        }
        omnibox = EditText(this).apply {
            setSingleLine()
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = EditorInfo.IME_ACTION_GO or EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING
            setSelectAllOnFocus(true)
            hint = if (privateMode) "Адрес сайта" else "Адрес или поиск Google"
            setTextColor(foregroundColor)
            setHintTextColor(if (dark) Color.rgb(185, 203, 199) else Color.rgb(63, 91, 87))
            setTextSize(15f)
            setPadding(px(13), 0, px(12), 0)
            background = GradientDrawable().apply { setColor(fieldColor); cornerRadius = px(21).toFloat() }
            importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
            isSaveEnabled = false
            setOnEditorActionListener { _, action, event ->
                val accepted = action == EditorInfo.IME_ACTION_GO ||
                    (event?.keyCode == android.view.KeyEvent.KEYCODE_ENTER && event.action == android.view.KeyEvent.ACTION_UP)
                if (accepted) go(text.toString())
                accepted
            }
        }
        header.addView(button(network, "Выбрать сеть браузера") { showModes() }, LinearLayout.LayoutParams(px(51), px(48)))
        header.addView(omnibox, LinearLayout.LayoutParams(0, px(42), 1f))
        countButton = button("1", "Список вкладок") { showTabs() }
        header.addView(countButton, LinearLayout.LayoutParams(px(44), px(48)))
        header.addView(button("⋮", "Меню браузера") { showMenu() }, LinearLayout.LayoutParams(px(42), px(48)))
        root.addView(header, LinearLayout.LayoutParams(-1, px(53)))

        stateLabel = text("", 12f).apply {
            setPadding(px(15), 0, px(10), px(4))
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
        }
        root.addView(stateLabel, LinearLayout.LayoutParams(-1, -2))
        progress = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply { max = 100; visibility = View.INVISIBLE }
        root.addView(progress, LinearLayout.LayoutParams(-1, px(2)))
        content = FrameLayout(this)
        root.addView(content, LinearLayout.LayoutParams(-1, 0, 1f))
        val lower = LinearLayout(this).apply { gravity = Gravity.CENTER }
        backButton = button("‹", "Назад") { if (networkEnabled) current()?.view?.goBack() }
        forwardButton = button("›", "Вперёд") { if (networkEnabled) current()?.view?.goForward() }
        retryButton = button("↻", "Обновить страницу или подключение") {
            val tab = current()
            if (networkEnabled && tab?.view != null) tab.view?.reload() else retryRoute()
        }
        listOf(backButton, forwardButton, retryButton, button("+", "Новая вкладка") { addTab(true) })
            .forEach { lower.addView(it, LinearLayout.LayoutParams(0, px(49), 1f)) }
        root.addView(lower, LinearLayout.LayoutParams(-1, -2))
        // setContentView installs DecorView. Do not query the window controller from
        // onCreate before that: some Android builds throw instead of returning null.
        setContentView(root)
        root.requestFocus()
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            root.setOnApplyWindowInsetsListener { view, insets ->
                val flags = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
                    WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
                view.windowInsetsController?.setSystemBarsAppearance(if (dark) 0 else flags, flags)
                val bounds = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
                view.setPadding(bounds.left, bounds.top, bounds.right, bounds.bottom)
                WindowInsets.CONSUMED
            }
            root.requestApplyInsets()
        }
    }

    private fun button(symbol: String, label: String, onClick: () -> Unit) =
        Button(this, null, android.R.attr.borderlessButtonStyle).apply {
            text = symbol
            isAllCaps = false
            setTextColor(foregroundColor)
            setTextSize(if (symbol.length > 1) 13f else 22f)
            minimumWidth = 0
            minWidth = 0
            setPadding(0, 0, 0, 0)
            contentDescription = label
            setOnClickListener { onClick() }
        }

    private fun text(value: String, size: Float) = TextView(this).apply {
        text = value
        setTextSize(size)
        setTextColor(foregroundColor)
    }

    private fun px(dp: Int) = (dp * resources.displayMetrics.density + 0.5f).toInt()

    @Deprecated("Compatibility below API 33")
    override fun onBackPressed() {
        val view = current()?.view
        if (networkEnabled && view?.canGoBack() == true) view.goBack() else finish()
    }

    companion object {
        private const val EXTRA_URL = "browser_url"
        private const val MAX_TABS = 8
        private var profileInitialized = false
    }
}
