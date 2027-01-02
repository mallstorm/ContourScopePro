package ms.contour.scope.dpi

import android.app.Activity
import android.app.Application
import android.content.Intent
import android.graphics.Color
import android.net.http.SslError
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.InputType
import android.view.ViewGroup
import android.view.WindowInsets
import android.webkit.CookieManager
import android.webkit.SslErrorHandler
import android.webkit.WebResourceRequest
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import androidx.webkit.ProxyConfig
import androidx.webkit.ProxyController
import androidx.webkit.WebViewFeature
import org.json.JSONObject
import org.json.JSONTokener
import java.net.URI
import java.util.concurrent.Executors

/** A visible, user-initiated YouTube web playback test. This activity has its
 * own WebView process, data profile and candidate SOCKS engine. It never
 * changes the user's cards, starts a VPN or downloads/extracts media files.
 * The user chooses and plays two distinct clips; we observe only media state. */
class DpiVideoTestActivity:Activity() {
    private val handler=Handler(Looper.getMainLooper())
    private val worker=Executors.newSingleThreadExecutor()
    private lateinit var engine:DpiEngine
    private lateinit var expectedNetwork:String
    private lateinit var token:String
    private lateinit var root:LinearLayout
    private lateinit var status:TextView
    private lateinit var link:EditText
    private lateinit var link2:EditText
    private lateinit var openButton:Button
    private lateinit var confirm:Button
    private lateinit var finishButton:Button
    private lateinit var playerSlot:LinearLayout
    private var web:WebView?=null
    private var tunnel:DpiVideoTunnel?=null
    private var meter=DpiPlaybackMeter()
    private var video:String?=null
    private var generation=0L
    private var startedAt=0L
    private var playing=false
    private var ready=false
    private var finished=false
    private var engineReady=false
    private var testing=false
    private val confirmedIds=mutableSetOf<String>()
    private var stableClips=0
    private var checkedBytes=0L
    private var checkedMs=0L
    @Volatile private var active=false
    @Volatile private var networkValid=false
    private val tick=object:Runnable {
        override fun run() {
            if(!active || finished)return
            networkValid=DpiControlGate.network(this@DpiVideoTestActivity)==expectedNetwork
            if(!networkValid || (engineReady && !engine.isAlive)) {
                stopClip()
                status.text="Сеть или тестовый движок изменились. Результат не засчитан."
                openButton.isEnabled=false
                finishButton.isEnabled=false
                resultCancel()
                return
            }
            val view=web
            val gateway=tunnel
            if(ready && view!=null && gateway!=null) {
                if(!hasWindowFocus() || !view.isShown || view.height<=0)meter.interrupt()
                else {
                    val seq=generation
                    view.evaluateJavascript(SAMPLE_JS) { raw ->
                        if(!active || seq!=generation || web!==view)return@evaluateJavascript
                        val id=DpiYoutubeLink.videoId(view.url.orEmpty())
                        if(id!=video) { meter.interrupt();playing=false }
                        else {
                            val o=runCatching { JSONObject(JSONTokener(raw).nextValue() as String) }.getOrNull()
                            if(o!=null && o.optBoolean("visible")) {
                                playing=o.optBoolean("playing") && !o.optBoolean("ad")
                                meter.observe(DpiPlaybackMeter.Sample(SystemClock.elapsedRealtime(),o.optDouble("t",Double.NaN),
                                    o.optInt("w"),o.optInt("ready"),o.optBoolean("playing"),o.optBoolean("ad"),o.optLong("frames",-1)))
                            } else meter.interrupt()
                        }
                        val count=meter.confirmed(gateway.mediaBytes)
                        confirm.isEnabled=count && id==video
                        val age=(SystemClock.elapsedRealtime()-startedAt)/1000
                        val webText=when {
                            count -> "Данные и воспроизведение подтверждены. Убедитесь, что это выбранный ролик, и засчитайте."
                            gateway.bytes>=DpiVideoTunnel.MAX_BYTES -> "Лимит данных достигнут. Ролик не подтверждён."
                            age>60 && !playing -> "Воспроизведение пока не началось. Проверьте страницу, согласие или сетевой сбой."
                            else -> "Нажмите воспроизведение в YouTube; проиграйте не менее 12 секунд."
                        }
                        status.text="Ролик ${confirmedIds.size+1}/2 · ${meter.playedMs/1000} с · CDN ${gateway.mediaBytes/1024} КБ · пауза сети ${meter.longestStallMs/1000.0} с\n$webText"
                    }
                }
            }
            handler.postDelayed(this,750)
        }
    }

    override fun onCreate(savedInstanceState:Bundle?) {
        super.onCreate(savedInstanceState)
        buildUi()
        token=intent.getStringExtra(EXTRA_TOKEN).orEmpty()
        expectedNetwork=intent.getStringExtra(EXTRA_NETWORK).orEmpty()
        val line=intent.getStringExtra(EXTRA_LINE).orEmpty()
        val args=intent.getStringArrayListExtra(EXTRA_ARGS).orEmpty()
        if(Application.getProcessName()!="$packageName:dpivideo" || token.length !in 16..64 || expectedNetwork.isBlank() ||
            DpiStrategySafety.reason(line)!=null || args.size>256 || args.any { it.length>8192 } ||
            // Never allow a caller to replace the test listener or run a daemon.
            DpiArgs.sanitize(args.filterNot { it=="--contour-block-udp443" }).removed.isNotEmpty()) {
            status.text="Недопустимый тестовый маршрут. Закройте окно."
            return
        }
        val capable=runCatching {
            if(!profileInitialized) {
                WebView.setDataDirectorySuffix("dpivideo")
                profileInitialized=true
            }
            WebViewFeature.isFeatureSupported(WebViewFeature.PROXY_OVERRIDE)
        }.getOrDefault(false)
        if(!capable) { status.text="WebView не поддерживает изолированный прокси. Видео-тест недоступен.";return }
        if(DpiControlGate.network(this)!=expectedNetwork) { status.text="Обычная сеть изменилась. Повторите проверку.";return }
        engine=DpiEngine(applicationContext)
        worker.execute {
            val problem=runCatching { engine.startIsolated(args,3000) }.getOrElse { it.message?:"Не удалось поднять движок" }
            handler.post {
                if(!active || isDestroyed || finished) { engine.stop();return@post }
                engineReady=problem==null
                networkValid=DpiControlGate.network(this)==expectedNetwork
                openButton.isEnabled=engineReady && networkValid
                finishButton.isEnabled=engineReady && networkValid
                status.text=problem ?: "Изолированный DPI готов. Вставьте HTTPS-ссылку на обычный ролик YouTube. Воспроизведение запускаете вы."
            }
        }
    }

    private fun buildUi() {
        root=LinearLayout(this).apply { orientation=LinearLayout.VERTICAL;setBackgroundColor(Color.rgb(12,34,42));setPadding(dp(10),dp(8),dp(10),dp(8)) }
        if(android.os.Build.VERSION.SDK_INT>=35)root.setOnApplyWindowInsetsListener { v,ins ->
            val b=ins.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
            v.setPadding(dp(10)+b.left,dp(8)+b.top,dp(10)+b.right,dp(8)+b.bottom);ins
        }
        fun text(value:String,size:Float)=TextView(this).apply { text=value;textSize=size;setTextColor(Color.rgb(220,232,232)) }
        root.addView(text("DPI · проверка двух роликов",20f))
        status=text("Проверяю временный маршрут…",14f);root.addView(status)
        fun input(prompt:String)=EditText(this).apply { hint=prompt;setTextColor(Color.WHITE);setHintTextColor(Color.LTGRAY)
            inputType=InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI;isSingleLine=true }
        link=input("Ссылка YouTube №1");link2=input("Ссылка YouTube №2")
        root.addView(link,LinearLayout.LayoutParams(-1,-2))
        root.addView(link2,LinearLayout.LayoutParams(-1,-2))
        val buttons=LinearLayout(this).apply { orientation=LinearLayout.HORIZONTAL }
        openButton=Button(this).apply { text="Открыть ролик";isEnabled=false;setOnClickListener { openClip() } }
        finishButton=Button(this).apply { text="Завершить";isEnabled=false;setOnClickListener { returnResult() } }
        buttons.addView(openButton,LinearLayout.LayoutParams(0,-2,1f));buttons.addView(finishButton,LinearLayout.LayoutParams(0,-2,1f))
        root.addView(buttons)
        confirm=Button(this).apply { text="Засчитать выбранный ролик";isEnabled=false;setOnClickListener { acceptClip() } }
        root.addView(confirm,LinearLayout.LayoutParams(-1,-2))
        playerSlot=LinearLayout(this).apply { orientation=LinearLayout.VERTICAL;setBackgroundColor(Color.BLACK) }
        root.addView(playerSlot,LinearLayout.LayoutParams(-1,0,1f))
        setContentView(root)
    }
    private fun dp(v:Int)=(v*resources.displayMetrics.density+0.5f).toInt()

    private fun openClip() {
        if(!active || !engineReady || confirmedIds.size>=2 || DpiControlGate.network(this)!=expectedNetwork)return
        val selectedLink=if(confirmedIds.isEmpty())link else link2
        val id=DpiYoutubeLink.videoId(selectedLink.text.toString())
        if(id==null || id in confirmedIds) { status.text="Нужна HTTPS-ссылка на другой ролик YouTube.";return }
        selectedLink.clearFocus()
        (getSystemService(INPUT_METHOD_SERVICE) as? android.view.inputmethod.InputMethodManager)
            ?.hideSoftInputFromWindow(selectedLink.windowToken,0)
        stopClip();testing=true;video=id;meter=DpiPlaybackMeter();openButton.isEnabled=false
        val seq=++generation
        val gateway=try { DpiVideoTunnel(engine.port) { active && networkValid && engine.isAlive } } catch (_:Exception) {
            status.text="Не удалось создать тестовый прокси.";openButton.isEnabled=true;return
        }
        tunnel=gateway
        val view=WebView(this)
        web=view;playerSlot.addView(view,LinearLayout.LayoutParams(-1,-1))
        view.settings.apply {
            javaScriptEnabled=true;domStorageEnabled=true;mediaPlaybackRequiresUserGesture=true
            allowFileAccess=false;allowContentAccess=false;cacheMode=android.webkit.WebSettings.LOAD_NO_CACHE
            mixedContentMode=android.webkit.WebSettings.MIXED_CONTENT_NEVER_ALLOW
            blockNetworkLoads=true
        }
        CookieManager.getInstance().setAcceptThirdPartyCookies(view,false)
        view.clearCache(true)
        view.webViewClient=object:WebViewClient() {
            override fun shouldOverrideUrlLoading(v:WebView,request:WebResourceRequest):Boolean {
                if(!request.isForMainFrame)return false
                val u=request.url
                return u.scheme!="https" || u.host !in setOf("www.youtube.com","m.youtube.com","youtube.com","consent.youtube.com","consent.google.com")
            }
            override fun onReceivedSslError(v:WebView,h:SslErrorHandler,e:SslError) { h.cancel() }
        }
        status.text="Подключаю браузер только к тестируемой стратегии…"
        try {
            val rules=ProxyConfig.Builder().addProxyRule("http://127.0.0.1:${gateway.port}").removeImplicitRules().build()
            ProxyController.getInstance().setProxyOverride(rules,{ task->handler.post(task) }) {
                if(!active || seq!=generation || web!==view || !networkValid || !engine.isAlive)return@setProxyOverride
                ready=true;startedAt=SystemClock.elapsedRealtime()
                view.settings.blockNetworkLoads=false
                view.loadUrl(DpiYoutubeLink.watch(id))
                openButton.isEnabled=true
            }
        } catch (_:Exception) { stopClip();status.text="WebView не подтвердил обязательный прокси. Прямой выход не используется.";openButton.isEnabled=true }
    }

    private fun acceptClip() {
        val id=video?:return;val gateway=tunnel?:return
        if(!active || !ready || id in confirmedIds || !meter.confirmed(gateway.mediaBytes) ||
            DpiYoutubeLink.videoId(web?.url.orEmpty())!=id || DpiControlGate.network(this)!=expectedNetwork)return
        confirmedIds+=id
        if(meter.stable(gateway.mediaBytes))stableClips++
        checkedBytes+=gateway.mediaBytes;checkedMs+=meter.playedMs.coerceAtMost(300_000L)
        stopClip()
        if(confirmedIds.size==1)link.isEnabled=false else link2.isEnabled=false
        if(confirmedIds.size==2) {
            status.text="Два разных ролика подтверждены. Стабильных: $stableClips из 2."
            openButton.isEnabled=false
            finishButton.text="Сохранить результат"
        } else {
            status.text="Первый ролик подтверждён. Откройте второй по ссылке №2."
            openButton.isEnabled=true
        }
    }
    private fun stopClip() {
        generation++;ready=false;playing=false;confirm.isEnabled=false
        web?.let { view ->
            runCatching { view.settings.blockNetworkLoads=true;view.stopLoading();view.onPause();(view.parent as? ViewGroup)?.removeView(view);view.destroy() }
        };web=null
        tunnel?.close();tunnel=null
    }
    private fun returnResult() {
        if(!engineReady || !active || !testing || DpiControlGate.network(this)!=expectedNetwork) { resultCancel();return }
        finished=true;stopClip()
        setResult(RESULT_OK,Intent().putExtra(EXTRA_TOKEN,token).putExtra("clips",confirmedIds.size)
            .putExtra("stable",stableClips).putExtra("bytes",checkedBytes).putExtra("played",checkedMs))
        finish()
    }
    private fun resultCancel() { finished=true;setResult(RESULT_CANCELED);finish() }

    override fun onStart() { super.onStart();active=true;handler.removeCallbacks(tick);handler.post(tick) }
    override fun onStop() {
        active=false;networkValid=false;handler.removeCallbacksAndMessages(null);stopClip()
        if(::engine.isInitialized)worker.execute { engine.stop() }
        if(!finished){setResult(RESULT_CANCELED);finish()}
        super.onStop()
    }
    override fun onDestroy() {
        active=false;networkValid=false;stopClip()
        if(::engine.isInitialized)runCatching { engine.stop() }
        worker.shutdownNow()
        if(profileInitialized)runCatching { CookieManager.getInstance().removeAllCookies(null) }
        super.onDestroy()
    }

    companion object {
        internal const val EXTRA_TOKEN="dpi.video.token"
        internal const val EXTRA_NETWORK="dpi.video.network"
        internal const val EXTRA_LINE="dpi.video.line"
        internal const val EXTRA_ARGS="dpi.video.args"
        private var profileInitialized=false
        // No JS bridge to native code, no extraction of streams or credentials.
        private const val SAMPLE_JS="""(function(){var v=document.querySelector('video');
            if(!v)return JSON.stringify({visible:false});
            var f=-1;try{var q=v.getVideoPlaybackQuality();if(q&&q.totalVideoFrames>0)f=q.totalVideoFrames;}catch(e){}
            var r=v.getBoundingClientRect();
            var visible=document.visibilityState==='visible'&&r.width>0&&r.height>0&&r.bottom>0&&r.top<innerHeight;
            var ad=!!document.querySelector('.ad-showing,.ad-interrupting');
            return JSON.stringify({visible:visible,t:v.currentTime,w:v.videoWidth,ready:v.readyState,playing:!v.paused&&!v.ended&&!v.seeking,ad:ad,frames:f});})()"""
    }
}
