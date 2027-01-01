package ms.contour.scope.uce

import org.json.JSONObject
import java.io.File
import java.net.URL
import java.util.concurrent.TimeUnit
import javax.net.ssl.HttpsURLConnection

/**
 * Opt-in experimental consumer WARP enrollment. Cloudflare has not published a third-party
 * Android enrollment SDK; this versioned contract is documented by the open-source wgcf
 * project. No app impersonation, TLS override, paid license, shared account or automatic retry.
 * An unsuccessful or unsupported enrollment cannot activate a route; private .conf import
 * remains available. Do not log request or response content.
 */
internal object CloudWarpEnrollment {
    const val TERMS = "https://www.cloudflare.com/application/terms/"
    private const val API = "https://api.cloudflareclient.com/v0a5641/reg"
    private const val PENDING = "warp.enrollment.pending.v1"
    private const val ATTEMPTED = "warp.enrollment.attempted.v1"
    private val lock = Any()

    fun enroll(engine: UceEngine): Long = synchronized(lock) {
        val state = engine.db.setting(PENDING)
        val cipher = KeystoreSecretCipher(engine.context)
        // A previously received valid registration can be recovered without creating another account.
        if (!state.isNullOrBlank()) {
            val saved = JSONObject(cipher.open(state))
            return@synchronized engine.importCloudWarp(profile(saved.getString("private"), saved.getJSONObject("response")))
        }
        require(engine.db.setting(ATTEMPTED) != "1") {
            "Предыдущая регистрация не подтверждена. Импортируйте индивидуальный профиль .conf"
        }
        require(engine.db.cloudWarpProfiles().isEmpty()) { "Профиль WARP уже сохранён" }
        val network = requireNotNull(engine.physicalNetwork()) { "Нет доступной физической сети" }
        val (privateKey, publicKey) = generate(engine.context)
        val json = request(publicKey, java.time.Instant.now().toString())
        val conn = network.openConnection(URL(API), java.net.Proxy.NO_PROXY) as HttpsURLConnection
        // Explicit user consent precedes this function; this flag prevents silent duplicate enrollment
        // if the request times out after Cloudflare accepted it.
        engine.db.putSetting(ATTEMPTED, "1")
        try {
            conn.requestMethod = "POST"
            conn.connectTimeout = 8000; conn.readTimeout = 10000
            conn.instanceFollowRedirects = false
            conn.doOutput = true
            conn.setRequestProperty("Content-Type", "application/json; charset=UTF-8")
            conn.setRequestProperty("User-Agent", "ContourScopePro/1.10")
            conn.setRequestProperty("Accept", "application/json")
            val bytes = json.toString().toByteArray(Charsets.UTF_8)
            conn.setFixedLengthStreamingMode(bytes.size)
            conn.outputStream.use { it.write(bytes) }
            val code = conn.responseCode
            if (code !in 200..299) {
                // Explicit HTTP rejection means no usable registration; do not circumvent it.
                if (code in 400..499 && code != 408 && code != 429) engine.db.putSetting(ATTEMPTED, "0")
                error("Cloudflare не принял экспериментальную регистрацию (HTTP $code). Используйте импорт .conf")
            }
            val reply = conn.inputStream.use { stream ->
                val out = java.io.ByteArrayOutputStream()
                val buffer = ByteArray(4096)
                while (out.size() <= 262144) {
                    val count = stream.read(buffer)
                    if (count < 0) break
                    if (count > 0) out.write(buffer, 0, count)
                }
                require(out.size() <= 262144) { "Ответ регистрации слишком большой" }
                JSONObject(out.toString("UTF-8"))
            }
            engine.db.putSetting(PENDING, cipher.seal(JSONObject().put("private",privateKey).put("response",reply).toString()))
            return@synchronized engine.importCloudWarp(profile(privateKey,reply))
        } finally { conn.disconnect() }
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
    internal fun request(publicKey:String, timestamp:String):JSONObject {
        require(validKey(publicKey))
        return JSONObject().put("key",publicKey).put("key_type","curve25519").put("tunnel_type","wireguard")
            .put("tos",timestamp).put("locale","ru_RU").put("model","ContourScope")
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
        val v6 = addresses.optString("v6").takeIf { it.isNotBlank() }?.let { ip(it,true) }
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
