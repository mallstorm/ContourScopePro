package ms.contour.scope.uce

import org.json.JSONObject
import java.io.File
import java.util.concurrent.TimeUnit
import ms.contour.scope.network.SafeHttpsPost

/**
 * Opt-in experimental consumer WARP enrollment. Cloudflare has not published a third-party
 * Android enrollment SDK; this versioned contract is documented by the open-source wgcf
 * project. No app impersonation, TLS override, paid license, shared account or automatic retry.
 * An unsuccessful or unsupported enrollment cannot activate a route; private .conf import
 * remains available. Do not log request or response content.
 */
internal class CloudEnrollmentProblem(message:String,val uncertain:Boolean=false): IllegalStateException(message)

internal object CloudWarpEnrollment {
    const val TERMS = "https://www.cloudflare.com/application/terms/"
    private const val API = "https://api.cloudflareclient.com/v0a5641/reg"
    private const val PENDING = "warp.enrollment.pending.v1"
    private const val ATTEMPTED = "warp.enrollment.attempted.v1"
    private val lock = Any()

    fun enroll(engine: UceEngine, allowNewAfterUncertain:Boolean=false, serverId:Long?=null): Long = synchronized(lock) {
        val state = engine.db.setting(PENDING)
        val cipher = KeystoreSecretCipher(engine.context)
        // An encrypted response, even if old, must be used before creating a new identity.
        if (!state.isNullOrBlank()) {
            try {
                val saved = JSONObject(cipher.open(state))
                val response=saved.getJSONObject("response")
                return@synchronized if(response.optJSONObject("config")!=null)
                    finishProfile(engine,cipher,saved.getString("private"),response,null)
                else CloudRegistrationRoute.open(engine,serverId).use { route ->
                    finishProfile(engine,cipher,saved.getString("private"),response,route)
                }
            } catch(e:InterruptedException) { throw e }
            catch (e:CloudEnrollmentProblem) { throw e }
            catch (_:Exception) { throw CloudEnrollmentProblem("Ответ Cloudflare сохранён, но профиль имеет несовместимый формат. Повторная регистрация не требуется; используйте импорт .conf.") }
        }
        val previousAttempt=engine.db.setting(ATTEMPTED) == "1"
        if (previousAttempt && !allowNewAfterUncertain)
            throw CloudEnrollmentProblem("Предыдущая регистрация не подтверждена: устройство могло быть создано. Можно явно разрешить одну новую попытку.",true)
        if (engine.db.cloudWarpProfiles().any { it.protocol == Protocol.WIREGUARD }) throw CloudEnrollmentProblem("Профиль WARP уже сохранён.")
        CloudRegistrationRoute.open(engine,serverId).use { route ->
            val (privateKey, publicKey) = try { generate(engine.context) }
                catch(_:Exception) { throw CloudEnrollmentProblem("Не удалось создать локальные ключи WireGuard. Регистрационный запрос не отправлялся.") }
            val version=android.os.Build.VERSION.RELEASE.orEmpty().take(20).split('.').mapNotNull { it.toIntOrNull() }.take(3)
            val osVersion=(version+listOf(0,0,0)).take(3).joinToString(".")
            val json = request(publicKey, java.time.Instant.now().toString(),osVersion)
            route.requireCurrent()
            engine.db.putSetting(ATTEMPTED, "1")
            fun restorePreviousAttempt() = engine.db.putSetting(ATTEMPTED,if(previousAttempt)"1" else "0")
            val response = try { route.post(API,json.toString().toByteArray(Charsets.UTF_8)) }
            catch(e:SafeHttpsPost.Failure) {
                if (!e.maybeSent) restorePreviousAttempt()
                val phase=when(e.phase) {
                    SafeHttpsPost.Phase.DNS -> "DNS / разрешение адреса"
                    SafeHttpsPost.Phase.TCP -> "TCP / подключение"
                    SafeHttpsPost.Phase.TLS -> "TLS / защищённое соединение"
                    SafeHttpsPost.Phase.SEND -> "отправка запроса"
                    SafeHttpsPost.Phase.RESPONSE -> "получение ответа"
                }
                val uncertain=e.maybeSent || previousAttempt
                val suffix=if(e.maybeSent) "Ответ не подтверждён; новая регистрация только после явного согласия."
                    else if(previousAttempt) "Этот запрос не отправлен; прежняя регистрация остаётся неопределённой."
                    else "Запрос не отправлен; можно повторить после смены сети."
                throw CloudEnrollmentProblem("WireGuard · ${route.label} · сбой: $phase. $suffix",uncertain)
            } catch(e:CloudEnrollmentProblem) {
                // Route refused before making the HTTP call. Preserve any older ambiguity.
                restorePreviousAttempt(); throw CloudEnrollmentProblem(e.message ?: "Маршрут недоступен",previousAttempt)
            } catch(e:InterruptedException) { throw e }
            catch(_:Exception) { throw CloudEnrollmentProblem("WireGuard · ${route.label} · запрос не завершён. Новая регистрация только после явного согласия.",true) }
            val code=response.status
            if(code !in 200..299) {
                val definite=code in 400..499 && code != 408 && code != 429
                if(definite)restorePreviousAttempt()
                throw CloudEnrollmentProblem("Cloudflare · ${route.label} · HTTP $code. " +
                    (if(definite && !previousAttempt) "Регистрация отклонена. Можно импортировать профиль или проверить MASQUE."
                    else "Результат регистрации неизвестен. Не повторяйте автоматически."),!definite || previousAttempt)
            }
            val reply=try { JSONObject(String(response.body,Charsets.UTF_8)) }
                catch(_:Exception) { throw CloudEnrollmentProblem("Cloudflare ответил HTTP $code, но вернул не JSON. Устройство могло быть создано.",true) }
            engine.db.putSetting(PENDING,cipher.seal(JSONObject().put("private",privateKey).put("response",reply).toString()))
            finishProfile(engine,cipher,privateKey,reply,route)
        }
    }

    /** Some registration replies have device credentials but no config. Read that exact
     * already-created device through the same explicitly chosen route, never re-enroll. */
    private fun finishProfile(engine:UceEngine,cipher:KeystoreSecretCipher,privateKey:String,reply:JSONObject,route:CloudRegistrationRoute?):Long {
        var response=reply
        if(response.optJSONObject("config")==null) {
            val id=response.optString("id")
            val token=response.optString("token")
            if(!id.matches(Regex("[A-Za-z0-9_-]{8,128}")) || token.isBlank() || token.length>4096 || token.any(Char::isISOControl))
                throw CloudEnrollmentProblem("Регистрация вернула неполные параметры устройства. Ответ сохранён; новая регистрация не требуется.")
            val path=route ?: throw CloudEnrollmentProblem("Устройство зарегистрировано; выберите доступный маршрут получения параметров.")
            val fetched=try { path.recover("$API/$id",token) }
                catch(e:InterruptedException) { throw e }
                catch(_:Exception) { throw CloudEnrollmentProblem("Параметры созданного устройства не получены; ответ регистрации сохранён.") }
            if(fetched.status !in 200..299 || fetched.body.isEmpty())
                throw CloudEnrollmentProblem("Параметры созданного устройства не получены: " + (if(fetched.status>0)"HTTP ${fetched.status}" else "сбой сети"))
            response=try { JSONObject(String(fetched.body,Charsets.UTF_8)) }
                catch(_:Exception) { throw CloudEnrollmentProblem("Cloudflare вернул неподдерживаемый формат параметров устройства.") }
            if(!response.has("id"))response.put("id",id)
            if(!response.has("token"))response.put("token",token)
            engine.db.putSetting(PENDING,cipher.seal(JSONObject().put("private",privateKey).put("response",response).toString()))
        }
        return try { engine.importCloudWarp(profile(privateKey,response)) }
            catch(_:Exception) { throw CloudEnrollmentProblem("Cloudflare ответил, но параметры WireGuard несовместимы. Ответ сохранён; новая регистрация не требуется.") }
    }

    private fun generate(context: android.content.Context): Pair<String,String> {
        val binary = File(context.applicationInfo.nativeLibraryDir, "libsingbox_exec.so")
        require(binary.canExecute()) { "Ядро WireGuard недоступно" }
        val process = ProcessBuilder(binary.absolutePath,"generate","wg-keypair").redirectErrorStream(true).start()
        try {
            check(process.waitFor(5,TimeUnit.SECONDS) && process.exitValue() == 0) { "Не удалось создать ключи WireGuard" }
            val fields = process.inputStream.bufferedReader().use { it.readLines() }
            fun key(name: String) = fields.firstOrNull { it.startsWith("$name: ") }?.substringAfter(": ")?.trim().orEmpty()
            val private = key("PrivateKey"); val public = key("PublicKey")
            require(validKey(private) && validKey(public)) { "Ядро вернуло неверный формат ключей" }
            return private to public
        } finally { process.destroyForcibly() }
    }
    private fun validKey(value:String) = runCatching { java.util.Base64.getDecoder().decode(value).size == 32 }.getOrDefault(false)
    internal fun request(publicKey:String, timestamp:String,osVersion:String=""):JSONObject {
        require(validKey(publicKey))
        return JSONObject().put("key",publicKey).put("key_type","curve25519").put("tunnel_type","wireguard")
            .put("tos",timestamp).put("locale","ru_RU").put("model","ContourScope").put("os_version",osVersion)
            .put("fcm_token","").put("install_id","").put("serial_number","")
    }
    internal fun profile(privateKey:String, response:JSONObject):String {
        require(validKey(privateKey))
        require(response.optString("tunnel_type","wireguard") == "wireguard") { "Cloudflare не выдал WireGuard" }
        val cfg = response.getJSONObject("config")
        val addresses = cfg.getJSONObject("interface").getJSONObject("addresses")
        fun ip(value:String, ipv6:Boolean):String {
            val plain = value.substringBefore('/')
            require(ProxyClient.isIpLiteral(plain) && plain.all { it in "0123456789ABCDEFabcdef.:" })
            val parsed = java.net.InetAddress.getByName(plain)
            require((parsed.address.size == 16) == ipv6)
            return plain + if (ipv6) "/128" else "/32"
        }
        val v4 = ip(addresses.getString("v4"),false)
        val v6 = addresses.optString("v6").takeIf { it.isNotBlank() && it != "null" }?.let { ip(it,true) }
        val peer = cfg.getJSONArray("peers").getJSONObject(0)
        val publicKey = peer.getString("public_key")
        require(validKey(publicKey)) { "Неверный ключ Peer" }
        val entry = peer.getJSONObject("endpoint")
        val hostField = entry.optString("host").takeIf { it.isNotBlank() && it != "null" }
        val ipField = entry.optString("v4").takeIf { it.isNotBlank() && it != "null" }
        val endpoint = hostField ?: ipField ?: error("Cloudflare не вернул IPv4 endpoint")
        val parts = endpoint.split(':')
        require(parts.size in 1..2 && CloudWarp.validEndpoint(parts.first().lowercase())) { "Неподдерживаемый endpoint Cloudflare" }
        val port = parts.getOrNull(1)?.toIntOrNull()?.takeIf { it in 1..65535 }
            ?: entry.optJSONArray("ports")?.optInt(0)?.takeIf { it in 1..65535 } ?: 2408
        val reserved = cfg.optString("client_id").takeIf { it.isNotBlank() }?.let { encoded ->
            runCatching { java.util.Base64.getDecoder().decode(encoded) }.getOrNull()?.takeIf { it.size == 3 }
                ?.joinToString(",") { (it.toInt() and 255).toString() }
        }
        return buildString {
            append("[Interface]\nPrivateKey = $privateKey\nAddress = $v4")
            if (v6 != null) append(", $v6")
            append("\nMTU = 1280\n[Peer]\nPublicKey = $publicKey\nAllowedIPs = 0.0.0.0/0")
            if (v6 != null) append(", ::/0")
            append("\nEndpoint = ${parts.first()}:$port\nPersistentKeepalive = 25\n")
            if (reserved != null) append("Reserved = $reserved\n")
        }
    }
}
