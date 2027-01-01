package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager
import libv2ray.CoreController
import ms.contour.scope.network.AddressGuard
import ms.contour.scope.network.PhysicalNetwork
import ms.contour.scope.network.SafeHttp
import ms.contour.scope.network.SafeHttpsPost
import ms.contour.scope.vpn.session.VpnSessionManager
import org.json.JSONArray
import org.json.JSONObject
import java.net.InetAddress
import java.net.ServerSocket
import java.util.UUID

/** Enrollment transport is separate from the saved WARP profile and runtime.
 * An explicit VLESS choice opens a restricted, authenticated temporary CONNECT
 * inlet: exactly the fixed registration host over the chosen single exit.
 * No default-route/selected-profile mutation or direct fallback. */
internal class CloudRegistrationRoute private constructor(
    private val engine: UceEngine,
    private val binding: ScanNetworkBinding,
    private val networkKey: String,
    private val lease: Long,
    private val controller: CoreController?,
    val proxy: SafeHttpsPost.LocalProxy?,
    val label: String
): AutoCloseable {
    private val manager = engine.context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager

    fun requireCurrent() {
        if (Thread.currentThread().isInterrupted) throw InterruptedException()
        if (!binding.available() || PhysicalNetwork.key(manager,binding.network)!=networkKey ||
            ScanNetworkBinding.select(manager)?.network != binding.network)
            throw CloudEnrollmentProblem("Сеть изменилась во время регистрации.")
        if (proxy != null && (!VpnSessionManager.ownsTemporaryCore(lease) || engine.connectionActive ||
                engine.scanning || manager.activeNetwork != binding.network || controller?.isRunning != true))
            throw CloudEnrollmentProblem("Временный маршрут регистрации перестал быть доступен.")
    }

    fun requireNativeDirect() {
        requireCurrent()
        if(proxy == null && (manager.activeNetwork != binding.network || engine.vpnPresent() ||
                VpnSessionManager.state.value.phase.occupies))
            throw CloudEnrollmentProblem("Для прямой регистрации MASQUE выключите VPN или выберите VLESS. Запрос не отправлен.")
    }

    fun post(url:String, json:ByteArray):SafeHttpsPost.Reply {
        requireCurrent()
        return if(proxy == null) SafeHttpsPost.onNetwork(binding.network,url,json,AGENT)
        else SafeHttpsPost.onLocalProxy(proxy,API_HOST,url,json,AGENT)
    }

    fun recover(url:String,token:String):SafeHttpsPost.Reply {
        requireCurrent()
        return if(proxy != null) SafeHttpsPost.getOnLocalProxy(proxy,API_HOST,url,AGENT,"Bearer $token")
        else {
            val response = SafeHttp.onNetwork(binding.network).get(SafeHttp.Request(url,false,requireHttps=true,
                maxRedirects=0,maxBytes=262144,headers=mapOf("Authorization" to "Bearer $token","User-Agent" to AGENT,"Accept" to "application/json")))
            SafeHttpsPost.Reply(response.status,if(response.ok)response.body else ByteArray(0))
        }
    }

    override fun close() {
        try { runCatching { controller?.stopLoop() } }
        finally { if(lease != 0L) VpnSessionManager.releaseTemporaryCore(lease) }
    }

    companion object {
        const val API_HOST = "api.cloudflareclient.com"
        private const val AGENT = "ContourScopePro/1.10"
        private const val INLET = "warp-registration-in"
        private const val EXIT = "warp-registration-vless"
        private const val DENY = "warp-registration-deny"

        fun eligible(server:ServerRecord):Boolean = server.userProvided && !server.blocked &&
            server.protocol==Protocol.VLESS && server.link.startsWith("vless://",ignoreCase=true) &&
            !SubscriptionImport.isErrorProfile(server) && runCatching {
                val stream=AppRouteConfig.outbound(server,null).optJSONObject("streamSettings")
                val security=stream?.optString("security")
                security=="tls" || security=="reality"
            }.getOrDefault(false)

        /** The first/default outbound is a deny. The only rule for a real exit matches
         * this local authenticated inlet, exactly the API host and TCP/443. */
        internal fun config(server:ServerRecord,address:InetAddress,proxy:SafeHttpsPost.LocalProxy):JSONObject {
            require(eligible(server)) { "Выберите собственный VLESS-профиль с TLS/Reality" }
            val selected=AppRouteConfig.outbound(server,address)
            require(selected.optString("protocol")=="vless")
            val security=selected.optJSONObject("streamSettings")?.optString("security")
            require(security == "tls" || security == "reality") { "Для регистрации нужен VLESS с TLS или Reality" }
            selected.put("tag",EXIT)
            val account=JSONObject().put("user",proxy.user).put("pass",proxy.password)
            val inbound=JSONObject().put("tag",INLET).put("listen","127.0.0.1").put("port",proxy.port)
                .put("protocol","http").put("settings",JSONObject().put("accounts",JSONArray().put(account))
                    .put("allowTransparent",false))
            val allow=JSONObject().put("type","field").put("inboundTag",JSONArray().put(INLET))
                .put("domain",JSONArray().put("full:$API_HOST")).put("port","443")
                .put("network","tcp").put("outboundTag",EXIT)
            val deny=JSONObject().put("type","field").put("inboundTag",JSONArray().put(INLET)).put("outboundTag",DENY)
            return JSONObject().put("log",JSONObject().put("loglevel","none"))
                .put("inbounds",JSONArray().put(inbound))
                .put("outbounds",JSONArray().put(JSONObject().put("tag",DENY).put("protocol","blackhole")).put(selected))
                .put("routing",JSONObject().put("domainStrategy","AsIs").put("rules",JSONArray().put(allow).put(deny)))
        }

        fun open(engine:UceEngine,serverId:Long?):CloudRegistrationRoute {
            val cm=engine.context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
            val binding=ScanNetworkBinding.select(cm) ?: throw CloudEnrollmentProblem("Физическая сеть не определена. Запрос не отправлен.")
            val stamp=PhysicalNetwork.key(cm,binding.network)
            if(stamp.isBlank())throw CloudEnrollmentProblem("Сеть не определена. Запрос не отправлен.")
            if(serverId==null)return CloudRegistrationRoute(engine,binding,stamp,0,null,null,binding.label)
            val server=engine.server(serverId)?.takeIf(::eligible)
                ?: throw CloudEnrollmentProblem("Выбранный VLESS-профиль недоступен. Запрос не отправлен.")
            if(engine.connectionActive || engine.scanning || engine.vpnPresent() || cm.activeNetwork!=binding.network)
                throw CloudEnrollmentProblem("Временно выключите текущие VPN/прокси и остановите сканирование: профиль регистрации запустится отдельно. Настройки карточек не меняются.")
            val lease=VpnSessionManager.reserveTemporaryCore()
            if(lease==0L)throw CloudEnrollmentProblem("Сначала остановите текущий VPN и дождитесь его остановки. Запрос не отправлен.")
            var core:CoreController?=null
            var ready=false
            try {
                val endpoint=AddressGuard.resolve(server.host,false,binding.network::getAllByName)
                val port=ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { it.localPort }
                val proxy=SafeHttpsPost.LocalProxy(port,"warp",UUID.randomUUID().toString())
                val json=config(server,endpoint,proxy)
                val started=newPrivateXrayController(engine.context)
                core=started
                started.startLoop(json.toString(),0)
                check(started.isRunning) { "Сервер не запустился" }
                val route=CloudRegistrationRoute(engine,binding,stamp,lease,started,proxy,"Через VLESS")
                route.requireCurrent()
                // Read-only TLS probe; any genuine HTTPS status proves transport,
                // not registration/auth success. No account is created by HEAD.
                val preflight=SafeHttpsPost.headOnLocalProxy(proxy,API_HOST,"https://$API_HOST/",AGENT)
                check(preflight.status in 100..599) { "API не ответил" }
                route.requireCurrent()
                ready=true
                return route
            } catch(e:InterruptedException) { throw e }
            catch(e:SafeHttpsPost.Failure) {
                throw CloudEnrollmentProblem("VLESS · проверка API не пройдена (${e.phase.name}). Регистрация не отправлена.")
            } catch(e:CloudEnrollmentProblem) { throw e }
            catch(_:Exception) { throw CloudEnrollmentProblem("Не удалось поднять выбранный защищённый VLESS или проверить API. Регистрация не отправлена.") }
            finally {
                if(!ready) { try { runCatching { core?.stopLoop() } } finally { VpnSessionManager.releaseTemporaryCore(lease) } }
            }
        }
    }
}
