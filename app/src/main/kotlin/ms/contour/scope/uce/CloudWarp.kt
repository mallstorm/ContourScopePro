package ms.contour.scope.uce

import ms.contour.scope.keys.SingBoxConfig

/** A WARP route is a user-supplied, private WireGuard device profile, not a public proxy.
 *  No default shared private key or account is ever bundled. */
internal object CloudWarp {
    const val SOURCE = "contour-cloud-warp"
    const val TRACE_URL = "https://www.cloudflare.com/cdn-cgi/trace"
    private const val MARKER = "# ContourScope Cloudflare WARP\n"

    fun isProfile(server: ServerRecord?) = server?.let {
        (it.protocol == Protocol.WIREGUARD && it.userProvided && it.sourceId == SOURCE) || CloudMasque.isProfile(it)
    } == true

    fun importProfile(raw: String): ServerRecord {
        if (raw.trimStart().startsWith("{")) return CloudMasque.importProfile(raw)
        require(raw.length in 20..12000) { "Требуется конфигурация WireGuard до 12 КБ" }
        val text = raw.trim().removePrefix("\uFEFF").removePrefix(MARKER.trimEnd()).trim()
        val imported = SingBoxConfig.importProfile(MARKER + text)
        require(imported.type == "wireguard") { "Нужен профиль WireGuard Cloudflare WARP" }
        // Use the same parser as the runtime; do not accept a profile which the engine cannot build.
        val config = org.json.JSONObject(SingBoxConfig.build(imported.link, 1080))
        val endpoint = config.getJSONArray("endpoints").getJSONObject(0)
        val peers = endpoint.getJSONArray("peers")
        require(peers.length() == 1) { "В профиле WARP должен быть один Peer" }
        val peer = peers.getJSONObject(0)
        val host = peer.getString("address").lowercase().trimEnd('.')
        // Cloudflare's published WARP ingress ranges, or its own endpoint host.
        require(validEndpoint(host)) { "Адрес Peer не похож на узел Cloudflare WARP" }
        val ips = peer.getJSONArray("allowed_ips")
        val allowed = (0 until ips.length()).map { ips.getString(it) }.toSet()
        require("0.0.0.0/0" in allowed) { "WARP-профиль должен включать маршрут IPv4 по умолчанию" }
        require(keyValid(endpoint.getString("private_key")) && keyValid(peer.getString("public_key"))) {
            "Неверный формат ключей WireGuard"
        }
        val parsed = requireNotNull(LinkParser.parse(imported.link, SOURCE, true)) { "Профиль не распознан" }
        return parsed.copy(name = "Cloudflare WARP · WireGuard")
    }

    private fun keyValid(value: String) = runCatching {
        java.util.Base64.getDecoder().decode(value).let { it.size == 32 && it.any { byte -> byte != 0.toByte() } }
    }.getOrDefault(false)

    internal fun validEndpoint(host: String): Boolean {
        if (host == "engage.cloudflareclient.com") return true
        if (!ProxyClient.isIpLiteral(host)) return false
        val bytes = runCatching { java.net.InetAddress.getByName(host).address.map { it.toInt() and 255 } }.getOrNull() ?: return false
        return if (bytes.size == 4) {
            // 162.159.192.0/24 and 162.159.193.0/24 used for WireGuard WARP.
            bytes[0] == 162 && bytes[1] == 159 && bytes[2] in 192..193
        } else bytes.size == 16 && bytes[0] == 0x26 && bytes[1] == 0x06 &&
            bytes[2] == 0x47 && bytes[3] == 0x00 && bytes[4] == 0x01 && bytes[5] == 0x00
    }

    private fun literalIp(ip:String):Boolean = ProxyClient.isIpLiteral(ip) &&
        ip.all { it in "0123456789abcdefABCDEF.:" } &&
        runCatching { java.net.InetAddress.getByName(ip) }.isSuccess

    data class Trace(val ip: String, val country: String, val warp: String)
    fun parseTrace(code: Int, body: String): Trace? {
        if (code != 200 || body.length > 16384) return null
        val values = body.lineSequence().mapNotNull { line ->
            val index = line.indexOf('=')
            if (index <= 0) null else line.substring(0,index) to line.substring(index + 1).trim()
        }.toList()
        fun exact(key: String) = values.filter { it.first == key }.singleOrNull()?.second.orEmpty()
        val warp = exact("warp")
        val ip = exact("ip")
        if (warp !in setOf("on", "plus") || !literalIp(ip)) return null
        val country = exact("loc").takeIf { it.matches(Regex("[A-Z]{2}")) }.orEmpty()
        return Trace(ip, country, warp)
    }
    fun verify(via: Upstream, timeout: Int = 6500): Trace? = runCatching {
        val response = ProxyClient.fetch(via, TRACE_URL, timeout, maxBytes = 16384)
        parseTrace(response.code,response.body)
    }.getOrNull()
}
