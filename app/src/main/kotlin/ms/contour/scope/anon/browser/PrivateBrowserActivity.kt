package ms.contour.scope.anon.browser

import android.app.Activity
import android.app.AlertDialog
import android.app.Application
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.http.SslError
import android.os.Build
import android.os.Bundle
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowManager
import android.webkit.CookieManager
import android.webkit.HttpAuthHandler
import android.webkit.SslErrorHandler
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
import android.widget.TextView
import java.io.ByteArrayInputStream

class TorCloudBrowserActivity : PrivateBrowserActivity() {
    override val tor = true
}

class I2pCloudBrowserActivity : PrivateBrowserActivity() {
    override val tor = false
}

/**
 * Displays an operator's HTTPS console, not the target site. The remote browser owns
 * the browser chrome (tabs, address, back/forward) and its network access.
 * The Android client never launches a local browser or routes targets on its own.
 */
abstract class PrivateBrowserActivity : Activity() {
    protected abstract val tor: Boolean
    private val network get() = if (tor) "Tor" else "I2P"
    private val suffix get() = if (tor) "torcloud" else "i2pcloud"
    private val storage by lazy { CloudConsoleSettings(this) }
    private var origin: CloudConsoleOrigin? = null
    private var web: WebView? = null
    private var pendingAuth: HttpAuthHandler? = null
    private var authDialog: AlertDialog? = null
    private var failed = false
    private var initialized = false
    private lateinit var root: LinearLayout
    private lateinit var hostView: TextView
    private lateinit var status: TextView
    private lateinit var surface: FrameLayout
    private lateinit var progress: ProgressBar
    private lateinit var refresh: Button
    private val dark get() = (resources.configuration.uiMode and 0x30) == 0x20
    private val backgroundColor get() = if (dark) Color.rgb(18, 23, 24) else Color.rgb(240, 245, 244)
    private val foregroundColor get() = if (dark) Color.rgb(226, 238, 235) else Color.rgb(20, 42, 37)
    private val addressSurface get() = if (dark) Color.rgb(37, 54, 51) else Color.rgb(218, 234, 229)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            val barAppearance = WindowInsetsControllerAppearance
            window.insetsController?.setSystemBarsAppearance(if (dark) 0 else barAppearance, barAppearance)
        }
        buildChrome()
        initialized = initializeProfile()
        if (!initialized) {
            showEmpty("Браузер недоступен", "Не удалось создать отдельный профиль WebView. Прямое подключение отключено.")
            return
        }
        applySettings(true)
    }

    override fun onResume() {
        super.onResume()
        if (initialized) applySettings(false)
    }

    private fun initializeProfile(): Boolean {
        if (Application.getProcessName() != "$packageName:$suffix") return false
        return runCatching {
            if (!profileInitialized) {
                WebView.setDataDirectorySuffix(suffix)
                profileInitialized = true
            }
        }.isSuccess
    }

    private fun applySettings(force: Boolean) {
        val choice = try {
            storage.read().let { if (tor) it.tor else it.i2p }
        } catch (_: Exception) {
            closeWeb()
            origin = null
            showEmpty("Ошибка настроек", "Не удалось прочитать адрес шлюза. Проверьте конфигурацию.")
            return
        }
        if (!force && choice == origin) return
        closeWeb()
        origin = choice
        if (choice == null) {
            showEmpty("Шлюз $network не настроен",
                "Укажите адрес собственного HTTPS-шлюза. Сайты открываются на сервере, а не в WebView телефона.")
            return
        }
        openConsole(choice)
    }

    private fun openConsole(allowed: CloudConsoleOrigin) {
        closeWeb()
        failed = false
        refresh.isEnabled = true
        hostView.text = allowed.host + (if (allowed.port == 443) "" else ":${allowed.port}")
        status.text = "Открываю HTTPS-консоль…"
        progress.visibility = View.VISIBLE
        val view = try { WebView(this) } catch (_: Exception) {
            showEmpty("WebView недоступен", "Не удалось открыть интерфейс сервера. Прямое подключение отключено.")
            return
        }
        web = view
        view.isFocusableInTouchMode = true
        view.settings.apply {
            javaScriptEnabled = true // noVNC console JS only; no Android bridge.
            domStorageEnabled = false
            allowFileAccess = false
            allowContentAccess = false
            mixedContentMode = android.webkit.WebSettings.MIXED_CONTENT_NEVER_ALLOW
            setGeolocationEnabled(false)
            setSupportMultipleWindows(false)
            javaScriptCanOpenWindowsAutomatically = false
            mediaPlaybackRequiresUserGesture = true
        }
        val cookiesReady = runCatching {
            CookieManager.getInstance().setAcceptCookie(false)
            CookieManager.getInstance().setAcceptThirdPartyCookies(view, false)
        }.isSuccess
        if (!cookiesReady) {
            closeWeb()
            showEmpty("Не удалось изолировать консоль", "WebView не подтвердил отключение cookie. Подключение не открыто.")
            return
        }
        view.webChromeClient = object : WebChromeClient() {
            override fun onProgressChanged(view: WebView, newProgress: Int) {
                if (web !== view || failed) return
                progress.progress = newProgress
                progress.visibility = if (newProgress == 100) View.INVISIBLE else View.VISIBLE
            }

            override fun onPermissionRequest(request: android.webkit.PermissionRequest) = request.deny()
        }
        view.webViewClient = object : WebViewClient() {
            override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
                if (allowed.permits(request.url.toString())) return false
                if (request.isForMainFrame && web === view) fail("Консоль попыталась перейти на другой адрес.")
                return true
            }

            override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse? {
                if (allowed.permits(request.url.toString())) return null
                return WebResourceResponse("text/plain", "UTF-8", 403, "Blocked", emptyMap(),
                    ByteArrayInputStream(ByteArray(0)))
            }

            override fun onPageStarted(view: WebView, url: String, favicon: android.graphics.Bitmap?) {
                if (web === view && !allowed.permits(url)) fail("Загрузка вне адреса шлюза остановлена.")
            }

            override fun onPageCommitVisible(view: WebView, url: String) {
                if (web === view && !failed && allowed.permits(url))
                    status.text = "Консоль загружена · статус сети смотрите в удалённом окне"
            }

            override fun onReceivedSslError(view: WebView, handler: SslErrorHandler, error: SslError) {
                handler.cancel()
                if (web === view) fail("Сертификат HTTPS не прошёл проверку.")
            }

            override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
                if (web === view && request.isForMainFrame) fail("Нет связи с HTTPS-шлюзом.")
            }

            override fun onReceivedHttpError(view: WebView, request: WebResourceRequest, errorResponse: WebResourceResponse) {
                if (web === view && request.isForMainFrame && errorResponse.statusCode != 401)
                    fail("HTTPS-шлюз ответил ошибкой ${errorResponse.statusCode}.")
            }

            override fun onReceivedHttpAuthRequest(view: WebView, handler: HttpAuthHandler, host: String, realm: String) {
                if (web !== view || failed || !allowed.matchesAuthHost(host)) {
                    handler.cancel()
                    return
                }
                promptAuthentication(view, allowed, handler)
            }

            override fun onRenderProcessGone(view: WebView, detail: android.webkit.RenderProcessGoneDetail): Boolean {
                if (web === view) fail("Окно консоли завершилось. Откройте его снова.")
                return true
            }
        }
        // No cache-backed visual indication of availability, credentials or site targets.
        view.settings.cacheMode = android.webkit.WebSettings.LOAD_NO_CACHE
        view.setDownloadListener { _, _, _, _, _ -> status.text = "Загрузки из удалённого окна на телефон отключены" }
        surface.addView(view, FrameLayout.LayoutParams(-1, -1))
        view.loadUrl(allowed.url)
    }

    private fun promptAuthentication(view: WebView, allowed: CloudConsoleOrigin, handler: HttpAuthHandler) {
        cancelAuthentication()
        pendingAuth = handler
        val name = input("Логин", InputType.TYPE_CLASS_TEXT, "")
        val pass = input("Пароль", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD, "")
        val fields = form().apply { addView(name); addView(pass) }
        val dialog = AlertDialog.Builder(this).setTitle("Вход в $network")
            .setMessage(allowed.host).setView(fields)
            .setPositiveButton("Войти", null)
            .setNegativeButton("Отмена") { _, _ ->
                if (pendingAuth === handler) { fail("Вы отменили вход в консоль.") }
            }.create()
        authDialog = dialog
        dialog.setOnDismissListener {
            if (authDialog === dialog) authDialog = null
            if (pendingAuth === handler) {
                pendingAuth = null
                handler.cancel()
                if (web === view) fail("Вы отменили вход в консоль.")
            }
        }
        dialog.show()
        dialog.window?.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            if (pendingAuth !== handler) return@setOnClickListener
            if (name.text.isBlank() || pass.text.isEmpty()) {
                name.error = "Введите логин и пароль"
                return@setOnClickListener
            }
            pendingAuth = null
            if (web === view && origin == allowed) {
                handler.proceed(name.text.toString(), pass.text.toString())
                name.text.clear()
                pass.text.clear()
                view.requestFocus()
            } else handler.cancel()
            dialog.dismiss()
        }
    }

    private fun cancelAuthentication() {
        val handler = pendingAuth
        val dialog = authDialog
        pendingAuth = null
        authDialog = null
        handler?.cancel()
        dialog?.dismiss()
    }

    private fun closeWeb() {
        val current = web
        web = null
        cancelAuthentication()
        if (current != null) {
            surface.removeView(current)
            current.stopLoading()
            current.destroy()
        }
        surface.removeAllViews()
    }

    private fun fail(detail: String) {
        if (failed) return
        failed = true
        closeWeb()
        showEmpty("Консоль отключена", detail)
    }

    private fun showEmpty(title: String, detail: String) {
        if (origin == null) hostView.text = "Адрес шлюза"
        status.text = "Нет соединения"
        progress.visibility = View.INVISIBLE
        refresh.isEnabled = origin != null && initialized
        surface.removeAllViews()
        val message = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setPadding(px(24), px(14), px(24), px(14))
            addView(label(title, 22f).apply {
                setTypeface(null, Typeface.BOLD)
                gravity = Gravity.CENTER
            })
            addView(label(detail, 15f).apply {
                setPadding(0, px(10), 0, px(12))
                gravity = Gravity.CENTER
            })
            addView(Button(context).apply {
                text = if (origin != null && initialized) "Повторить" else "Указать шлюз"
                isEnabled = initialized
                setOnClickListener { if (origin != null) applySettings(true) else configure() }
            })
        }
        surface.addView(message, FrameLayout.LayoutParams(-1, -1))
    }

    private fun configure() {
        val initial = runCatching { storage.read() }.getOrDefault(CloudConsoleEndpoints())
        val torAddress = input("https://tor.example.com", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI, initial.tor?.url.orEmpty())
        val i2pAddress = input("https://i2p.example.com", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI, initial.i2p?.url.orEmpty())
        val fields = form().apply {
            addView(label("Консоль Tor", 13f)); addView(torAddress)
            addView(label("Консоль I2P", 13f)); addView(i2pAddress)
        }
        val dialog = AlertDialog.Builder(this).setTitle("Адреса облачных сеансов")
            .setMessage("Два отдельных HTTPS-шлюза. Без путей, параметров и логинов в адресе. Пустое поле отключает сеанс.")
            .setView(fields)
            .setPositiveButton("Сохранить", null)
            .setNegativeButton("Отмена", null).create()
        dialog.show()
        dialog.window?.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val t = torAddress.text.toString().trim()
            val i = i2pAddress.text.toString().trim()
            val pair = CloudConsoleEndpoints(CloudConsoleOrigin.parse(t), CloudConsoleOrigin.parse(i))
            if (t.isNotEmpty() && pair.tor == null) {
                torAddress.error = "Нужен корректный адрес https:// без пути"
                return@setOnClickListener
            }
            if (i.isNotEmpty() && pair.i2p == null) {
                i2pAddress.error = "Нужен корректный адрес https:// без пути"
                return@setOnClickListener
            }
            if (!pair.distinct()) {
                i2pAddress.error = "Для I2P нужен отдельный HTTPS-адрес"
                return@setOnClickListener
            }
            if (runCatching { storage.write(pair) }.isFailure) {
                i2pAddress.error = "Не удалось сохранить настройки"
                return@setOnClickListener
            }
            dialog.dismiss()
            applySettings(true)
        }
    }

    private fun switchNetwork() {
        val target = if (tor) I2pCloudBrowserActivity::class.java else TorCloudBrowserActivity::class.java
        startActivity(Intent(this, target))
        finish()
    }

    private fun buildChrome() {
        root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(backgroundColor) }
        val primary = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(6), px(2), px(6), px(2))
        }
        val back = toolButton("‹", "Закрыть окно браузера") { finish() }
        val toggle = toolButton(network, "Переключить облачный сеанс Tor / I2P") { switchNetwork() }
        toggle.setTypeface(null, Typeface.BOLD)
        hostView = label("Адрес шлюза", 14f).apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(10), 0, px(5), 0)
            isSingleLine = true
            ellipsize = android.text.TextUtils.TruncateAt.END
            background = GradientDrawable().apply { setColor(addressSurface); cornerRadius = px(21).toFloat() }
            setOnClickListener { if (initialized) configure() }
        }
        refresh = toolButton("↻", "Переподключить HTTPS-консоль") { applySettings(true) }
        val options = toolButton("⋮", "Настройки облачных шлюзов") { if (initialized) configure() }
        primary.addView(back, LinearLayout.LayoutParams(px(44), px(48)))
        primary.addView(toggle, LinearLayout.LayoutParams(px(58), px(48)))
        primary.addView(hostView, LinearLayout.LayoutParams(0, px(38), 1f))
        primary.addView(refresh, LinearLayout.LayoutParams(px(44), px(48)))
        primary.addView(options, LinearLayout.LayoutParams(px(44), px(48)))
        root.addView(primary, LinearLayout.LayoutParams(-1, -2))
        status = label("Облачная консоль · $network", 12f).apply {
            setPadding(px(14), 0, px(8), px(4))
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
        }
        root.addView(status, LinearLayout.LayoutParams(-1, -2))
        progress = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            visibility = View.INVISIBLE
        }
        root.addView(progress, LinearLayout.LayoutParams(-1, px(2)))
        surface = FrameLayout(this)
        root.addView(surface, LinearLayout.LayoutParams(-1, 0, 1f))
        setContentView(root)
        if (Build.VERSION.SDK_INT >= 30) {
            root.setOnApplyWindowInsetsListener { view, insets ->
                val bars = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
                view.setPadding(bars.left, bars.top, bars.right, bars.bottom)
                WindowInsets.CONSUMED
            }
            root.requestApplyInsets()
        }
    }

    private fun toolButton(text: String, a11y: String, click: () -> Unit) =
        Button(this, null, android.R.attr.borderlessButtonStyle).apply {
            this.text = text
            setAllCaps(false)
            setTextColor(foregroundColor)
            setTextSize(if (text.length > 1) 14f else 22f)
            minimumWidth = 0
            minWidth = 0
            setPadding(0, 0, 0, 0)
            contentDescription = a11y
            setOnClickListener { click() }
        }

    private fun label(text: String, size: Float) = TextView(this).apply {
        this.text = text; setTextSize(size); setTextColor(foregroundColor)
    }

    private fun form() = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(px(20), px(4), px(20), px(8))
    }

    private fun input(label: String, kind: Int, initial: String) = EditText(this).apply {
        hint = label
        inputType = kind
        isSingleLine = true
        importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
        isSaveEnabled = false
        setText(initial)
    }

    private fun px(value: Int) = (value * resources.displayMetrics.density + .5f).toInt()

    override fun onPause() {
        web?.onPause()
        super.onPause()
    }

    override fun onPostResume() {
        super.onPostResume()
        web?.onResume()
    }

    override fun onDestroy() {
        closeWeb()
        super.onDestroy()
    }

    private companion object {
        const val WindowInsetsControllerAppearance = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
            android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
        // Each OS process has its own static instance; no other WebView may initialize first.
        var profileInitialized = false
    }
}
