package ms.contour.scope.uce

import android.content.Context
import org.json.JSONObject
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.util.Base64
import java.util.concurrent.TimeUnit
import java.security.KeyFactory
import java.security.interfaces.ECPublicKey
import java.security.spec.X509EncodedKeySpec

/** Independent, pinned usque SOCKS adapter. The existing Android VPN and sing-box remain untouched. */
internal object CloudMasque {
    const val SOURCE = "contour-cloud-masque"
    private const val PREFIX = "warpmasque://profile/"
    private const val ATTEMPTED = "warp.masque.enrollment.attempted.v1"
    private const val PENDING = "warp.masque.enrollment.pending.v1"
    private val enrollmentLock = Any()

    fun isProfile(server:ServerRecord?) = server?.let {
        it.protocol == Protocol.WARP_MASQUE && it.userProvided && it.sourceId == SOURCE
    } == true

    private fun processBuilder(args:List<String>):ProcessBuilder = ProcessBuilder(args).apply {
        // Ambient HTTP_PROXY/HTTPS_PROXY must not silently alter this selected route.
        environment().keys.filter { it.lowercase() in setOf("http_proxy","https_proxy","all_proxy","no_proxy") }
            .toList().forEach { environment().remove(it) }
    }

    private fun binary(context:Context):File = File(context.applicationInfo.nativeLibraryDir,"libusque_exec.so")
        .also { check(it.canExecute()) { "Адаптер MASQUE недоступен" } }

    /** Only Cloudflare ingress addresses, never a user-supplied execution command/hook. */
    fun validEndpoint(address:String):Boolean {
        if (!ProxyClient.isIpLiteral(address) || !address.all { it in "0123456789ABCDEFabcdef.:" }) return false
        val bytes=runCatching { InetAddress.getByName(address).address.map { it.toInt() and 255 } }.getOrNull() ?: return false
        return if(bytes.size==4) bytes[0]==162 && bytes[1]==159 && bytes[2] in 197..198
        else bytes.size==16 && bytes[0]==0x26 && bytes[1]==0x06 && bytes[2]==0x47 && bytes[3]==0 &&
            bytes[4]==1 && bytes[5] in 2..3
    }

    fun importProfile(raw:String):ServerRecord {
        val clean = validate(raw)
        val encoded = Base64.getUrlEncoder().withoutPadding().encodeToString(clean.toString().toByteArray(Charsets.UTF_8))
        val link = PREFIX + encoded
        return ServerRecord(fingerprint=Fingerprint.sha256(link),protocol=Protocol.WARP_MASQUE,
            host=clean.getString("endpoint_v4"),port=443,name="Cloudflare WARP · MASQUE",link=link,sourceId=SOURCE,userProvided=true)
    }

    internal fun validate(raw:String):JSONObject {
        require(raw.length in 100..12000) { "Нужен JSON-конфиг MASQUE usque до 12 КБ" }
        val node=JSONObject(raw)
        val endpoint=node.getString("endpoint_v4")
        require(validEndpoint(endpoint) && !endpoint.contains(':')) { "Неверный IPv4 вход WARP MASQUE" }
        val h2=node.optString("endpoint_h2_v4").ifBlank { "162.159.198.2" }
        require(validEndpoint(h2) && !h2.contains(':')) { "Неверный IPv4 вход WARP HTTP/2" }
        val key=node.getString("private_key")
        val privateBytes=Base64.getDecoder().decode(key)
        require(privateBytes.size in 80..1024 && privateBytes[0]==0x30.toByte()) { "Неверный ключ MASQUE" }
        val pem=node.getString("endpoint_pub_key").trim()
        require(pem.startsWith("-----BEGIN PUBLIC KEY-----") && pem.endsWith("-----END PUBLIC KEY-----"))
        val publicBytes=Base64.getDecoder().decode(pem.removePrefix("-----BEGIN PUBLIC KEY-----")
            .removeSuffix("-----END PUBLIC KEY-----").filterNot(Char::isWhitespace))
        require(KeyFactory.getInstance("EC").generatePublic(X509EncodedKeySpec(publicBytes)) is ECPublicKey) { "Неверный ключ Cloudflare" }
        fun ip(keyName:String, v6:Boolean, optional:Boolean=false):String {
            val value=node.optString(keyName).trim()
            if(optional && value.isEmpty())return ""
            require(ProxyClient.isIpLiteral(value) && value.all { it in "0123456789ABCDEFabcdef.:" })
            require((InetAddress.getByName(value).address.size==16)==v6)
            return value
        }
        val clean=JSONObject().put("private_key",key).put("endpoint_pub_key",pem)
            .put("endpoint_v4", endpoint).put("endpoint_h2_v4",h2)
            .put("ipv4",ip("ipv4",false)).put("ipv6",ip("ipv6",true,true))
        for (name in listOf("endpoint_v6","endpoint_h2_v6")) {
            val value=node.optString(name).trim()
            if(value.isNotEmpty())require(validEndpoint(value) && value.contains(':'))
            clean.put(name,value)
        }
        for (name in listOf("id","access_token")) {
            val value=node.optString(name)
            require(value.length<=4096)
            clean.put(name,value)
        }
        return clean
    }

    fun decode(server:ServerRecord):String {
        require(isProfile(server) && server.link.startsWith(PREFIX))
        val raw=String(Base64.getUrlDecoder().decode(server.link.removePrefix(PREFIX)),Charsets.UTF_8)
        return validate(raw).toString()
    }

    class Runtime(val process:Process,val port:Int,val mode:String,private val config:File) {
        val alive get()=process.isAlive
        fun stop() {
            process.destroyForcibly()
            runCatching { process.waitFor(1,TimeUnit.SECONDS) }
            config.delete()
        }
    }

    /** Try authenticated H3 and then H2; only a positive Cloudflare egress trace selects a mode. */
    fun start(context:Context,server:ServerRecord,user:String,password:String):Runtime {
        require(user.isNotBlank() && password.isNotBlank()) { "Нужна локальная авторизация MASQUE" }
        val raw=decode(server)
        for (h2 in listOf(false,true)) {
            if(Thread.currentThread().isInterrupted)throw InterruptedException()
            val config=File.createTempFile("warp-masque-", ".json",context.cacheDir)
            var runtime:Runtime?=null
            var keep=false
            try {
                config.writeText(raw)
                val port=ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { it.localPort }
                val args=mutableListOf(binary(context).absolutePath,"-c",config.absolutePath,"socks",
                    "-b","127.0.0.1","-p",port.toString(),"-u",user,"-w",password,"--always-reconnect")
                if(h2)args += "--http2"
                val process=processBuilder(args).redirectErrorStream(true).redirectOutput(File("/dev/null")).start()
                val started=Runtime(process,port,if(h2)"MASQUE/H2" else "MASQUE/H3",config)
                runtime=started
                val deadline=System.nanoTime()+TimeUnit.SECONDS.toNanos(5)
                while(System.nanoTime()<deadline && started.alive) {
                    if(Thread.currentThread().isInterrupted)throw InterruptedException()
                    val ready=runCatching { java.net.Socket().use { it.connect(java.net.InetSocketAddress("127.0.0.1",port),250) } }.isSuccess
                    if(ready) {
                        if(CloudWarp.verify(Upstream(Protocol.SOCKS5,"127.0.0.1",port,user,password),6500)!=null) {
                            keep=true;return started
                        }
                        break
                    }
                    Thread.sleep(120)
                }
            } finally { if(!keep) { runtime?.stop();config.delete() } }
        }
        error("Cloudflare MASQUE не подтверждён по H3 или H2")
    }

    /** Only called after the user's explicit consent; new independent identity,
     * never enroll an existing WG device. A VLESS registration route is used
     * solely by this child process and is closed before WARP can be selected. */
    fun enroll(engine:UceEngine, allowNewAfterUncertain:Boolean=false, serverId:Long?=null):Long = synchronized(enrollmentLock) {
        val cipher=KeystoreSecretCipher(engine.context)
        engine.db.setting(PENDING)?.takeIf { it.isNotBlank() }?.let {
            return@synchronized engine.importCloudWarp(cipher.open(it))
        }
        val previousAttempt=engine.db.setting(ATTEMPTED)=="1"
        if(previousAttempt && !allowNewAfterUncertain) throw CloudEnrollmentProblem("Предыдущая регистрация MASQUE не подтверждена; устройство могло быть создано. Можно явно разрешить одну новую попытку.",true)
        if(engine.db.cloudWarpProfiles().any(::isProfile)) throw CloudEnrollmentProblem("Профиль MASQUE уже сохранён.")
        val executable=try { binary(engine.context) } catch(_:Exception) { throw CloudEnrollmentProblem("Адаптер MASQUE недоступен. Запрос не отправлен.") }
        CloudRegistrationRoute.open(engine,serverId).use { route ->
            route.requireNativeDirect()
            val file=File.createTempFile("warp-masque-enroll-", ".json",engine.context.cacheDir)
            file.delete()
            val log=File.createTempFile("warp-masque-enroll-", ".log",engine.context.cacheDir)
            var process:Process?=null
            try {
                route.requireCurrent()
                engine.db.putSetting(ATTEMPTED,"1")
                val builder=processBuilder(listOf(executable.absolutePath,"-c",file.absolutePath,"register",
                    "--accept-tos","--name","ContourScope","--model","ContourScope","--locale","ru_RU"))
                    .redirectErrorStream(true).redirectOutput(log)
                // Pinned usque's API uses Go's default HTTP transport, which
                // honors HTTPS_PROXY/HTTP_PROXY. Scope these only to enrollment.
                route.proxy?.let { proxy ->
                    builder.environment()["HTTPS_PROXY"]=proxy.environmentUrl()
                    builder.environment()["HTTP_PROXY"]=proxy.environmentUrl()
                }
                val started=builder.start()
                process=started
                val deadline=System.nanoTime()+TimeUnit.SECONDS.toNanos(75)
                var finished=false
                while(System.nanoTime()<deadline) {
                    if(started.waitFor(250,TimeUnit.MILLISECONDS)) { finished=true;break }
                    route.requireCurrent()
                }
                if(!finished || started.exitValue()!=0 || !file.isFile || file.length()>12000) {
                    val info=runCatching { log.readText().take(16000).lowercase() }.getOrDefault("")
                    val phase=when { !finished -> "тайм-аут регистрации"; "failed to enroll" in info -> "запись ключа устройства"; "certificate" in info || "tls" in info -> "TLS"; "no such host" in info || "dns" in info -> "DNS"; "connection refused" in info || "failed to send" in info -> "соединение с Cloudflare"; "failed to register" in info -> "ответ регистрации"; else -> "получение конфигурации" }
                    throw CloudEnrollmentProblem("MASQUE · ${route.label} · сбой: $phase. Результат запроса неизвестен; повтор только после явного согласия.",true)
                }
                val raw=validate(file.readText()).toString()
                engine.db.putSetting(PENDING,cipher.seal(raw))
                engine.importCloudWarp(raw)
            } catch(e:InterruptedException) { throw e }
            catch(e:CloudEnrollmentProblem) {
                if(process==null)engine.db.putSetting(ATTEMPTED,if(previousAttempt)"1" else "0")
                throw CloudEnrollmentProblem(e.message.orEmpty(),e.uncertain || process!=null || previousAttempt)
            } catch(_:Exception) {
                if(process==null) {
                    engine.db.putSetting(ATTEMPTED,if(previousAttempt)"1" else "0")
                    throw CloudEnrollmentProblem("MASQUE · не удалось запустить регистрацию. Запрос не отправлен.",previousAttempt)
                }
                throw CloudEnrollmentProblem("MASQUE · не удалось получить совместимый профиль. Результат регистрации неизвестен.",true)
            } finally { process?.destroyForcibly();file.delete();log.delete() }
        }
    }
}
