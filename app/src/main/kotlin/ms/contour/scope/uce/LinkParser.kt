package ms.contour.scope.uce

import ms.contour.scope.network.AddressGuard
import org.json.JSONArray
import org.json.JSONObject
import ms.contour.scope.XrayProfileParser
import ms.contour.scope.keys.KeyBlocklistStore

/** Разбор, нормализация и дедупликация: TXT, CSV, JSON, YAML, Base64-подписки и ссылки профилей. */
object LinkParser {
    const val MAX_INPUT = 4 * 1024 * 1024
    const val MAX_LINK = 16 * 1024

    data class Proxy(val protocol: Protocol, val host: String, val port: Int, val user: String, val password: String, val name: String)

    private val HOSTNAME = Regex("^(?=.{1,253}$)[A-Za-z0-9_]([A-Za-z0-9_-]{0,62})(\\.[A-Za-z0-9_]([A-Za-z0-9_-]{0,62}))*\\.?$")
    private val IPV4 = Regex("^((25[0-5]|2[0-4]\\d|1?\\d?\\d)\\.){3}(25[0-5]|2[0-4]\\d|1?\\d?\\d)$")
    private val IPV6 = Regex("^[0-9a-fA-F:.]{2,45}$")
    private val LINK = Regex("(?i)(?<![A-Za-z0-9+.-])(vless|vmess|trojan|ss|hysteria2|hy2|tuic|wireguard|wg|anytls|socks5h|socks5|socks4a|socks4|socks|https|http|httpproxy)://[^\\s\"'<>`|,]{4,}")

    fun validHost(host: String): Boolean = when {
        host.contains(':') -> IPV6.matches(host)
        host.all { it.isDigit() || it == '.' } -> IPV4.matches(host)
        else -> HOSTNAME.matches(host) && host.contains('.') || host == "localhost"
    }

    /** scheme://[user:pass@]host:port[#имя] без пути; ссылки на веб-страницы прокси не являются. */
    fun parseProxy(link: String): Proxy? {
        val scheme = link.substringBefore("://", "")
        val protocol = Protocol.of(scheme)?.takeIf { it.classic } ?: return null
        var rest = link.substringAfter("://")
        val name = ProxyClient.decode(rest.substringAfter('#', ""))
        rest = rest.substringBefore('#').substringBefore('?').removeSuffix("/")
        if (rest.contains('/')) return null
        var user = ""; var password = ""
        if (rest.contains('@')) {
            var info = rest.substringBeforeLast('@'); rest = rest.substringAfterLast('@')
            if (!info.contains(':') && scheme.lowercase().startsWith("socks")) {
                // Диалект v2rayNG: userinfo в Base64.
                val decoded = decodeBase64(info)
                if (decoded != null && decoded.contains(':')) info = decoded
            }
            user = ProxyClient.decode(info.substringBefore(':'))
            password = ProxyClient.decode(info.substringAfter(':', ""))
        }
        val host: String; val portText: String
        if (rest.startsWith("[")) {
            host = rest.substringAfter('[').substringBefore(']'); portText = rest.substringAfter(']').removePrefix(":")
        } else {
            if (rest.count { it == ':' } != 1) return null
            host = rest.substringBefore(':'); portText = rest.substringAfter(':')
        }
        val port = portText.toIntOrNull() ?: return null
        if (port !in 1..65535 || !validHost(host)) return null
        return Proxy(protocol, host.lowercase().trimEnd('.'), port, user, password, name)
    }

    fun canonical(proxy: Proxy): String {
        fun enc(v: String) = java.net.URLEncoder.encode(v, "UTF-8").replace("+", "%20")
        val auth = if (proxy.user.isEmpty() && proxy.password.isEmpty()) "" else enc(proxy.user) + ":" + enc(proxy.password) + "@"
        val host = if (proxy.host.contains(':')) "[${proxy.host}]" else proxy.host
        return "${proxy.protocol.wire}://$auth$host:${proxy.port}"
    }

    fun parse(link: String, sourceId: String, userProvided: Boolean): ServerRecord? {
        val raw = link.trim()
        if (raw.length > MAX_LINK) return null
        if (raw.startsWith("{")) return parseXrayJson(raw, sourceId, userProvided)
        val protocol = Protocol.of(raw.substringBefore("://", "")) ?: return null
        if (protocol.classic) {
            val p = parseProxy(raw) ?: return null
            if (!userProvided && privateLiteral(p.host)) return null
            return ServerRecord(
                fingerprint = Fingerprint.proxy(p.protocol, p.host, p.port, p.user, p.password),
                protocol = p.protocol, host = p.host, port = p.port, name = p.name.ifBlank { p.host },
                link = canonical(p), sourceId = sourceId, userProvided = userProvided
            )
        }
        return try {
            val host: String; val port: Int; val name: String
            if (protocol.engine == Engine.XRAY) {
                val parsed = XrayProfileParser.parse(raw)
                val endpoint = parsed.endpoint
                host = endpoint.substringBeforeLast(':').trim('[', ']'); port = endpoint.substringAfterLast(':').toInt(); name = parsed.name
            } else if (raw.contains("://profile/")) {
                val body = decodeBase64(raw.substringAfter("://profile/").substringBefore('#')) ?: return null
                val target = Regex("(?im)^\\s*(?:Endpoint\\s*=\\s*|remote\\s+)(\\[[^\\]]+\\]|[^:\\s]+)[:\\s]+(\\d+)").find(body) ?: return null
                host = target.groupValues[1].trim('[', ']'); port = target.groupValues[2].toInt(); name = protocol.title
            } else {
                val m = Regex("^[A-Za-z0-9]+://[^@/?#]+@(\\[[0-9a-fA-F:]+\\]|[^:/?#\\[\\]]+):(\\d{1,5})").find(raw) ?: return null
                host = m.groupValues[1].trim('[', ']'); port = m.groupValues[2].toInt()
                name = ProxyClient.decode(raw.substringAfter('#', ""))
            }
            if (port !in 1..65535 || !validHost(host) || (!userProvided && privateLiteral(host))) null
            else ServerRecord(fingerprint = KeyBlocklistStore.fingerprint(raw), protocol = protocol, host = host.lowercase(), port = port,
                name = name.ifBlank { host }.take(120), link = raw, sourceId = sourceId, userProvided = userProvided)
        } catch (_: Exception) { null }
    }

    private fun privateLiteral(host: String): Boolean = host == "localhost" || host.endsWith(".local") ||
        (ProxyClient.isIpLiteral(host) && runCatching { !AddressGuard.isPublic(java.net.InetAddress.getByName(host)) }.getOrDefault(true))

    fun decodeBase64(text: String): String? {
        val clean = text.filterNot { it.isWhitespace() }.trimEnd('=').replace('-', '+').replace('_', '/')
        if (clean.isEmpty() || clean.length % 4 == 1 || !clean.all { it.isLetterOrDigit() || it == '+' || it == '/' }) return null
        return runCatching { String(java.util.Base64.getDecoder().decode(clean + "=".repeat((4 - clean.length % 4) % 4)), Charsets.UTF_8) }.getOrNull()
    }

    /**
     * Извлекает ссылки из произвольного содержимого. [defaultProtocol] применяется к строкам без схемы
     * (ip:port, ip:port:user:pass, CSV).
     */
    fun extract(content: String, defaultProtocol: Protocol? = null, limit: Int = 200_000): Sequence<String> = sequence {
        var text = content.take(MAX_INPUT).removePrefix("\uFEFF").trim()
        if (!text.contains("://") && text.length > 40 && !text.contains(' '))
            decodeBase64(text.filterNot { it.isWhitespace() })?.let { text = it }
        else if (!text.contains("://") && text.length > 120 && !text.contains(':') && !text.contains(',')) decodeBase64(text)?.let { text = it }
        var count = 0
        if (text.startsWith("{") || text.startsWith("[")) {
            val fromJson = runCatching { json(text, defaultProtocol) }.getOrDefault(emptyList())
            if (fromJson.isNotEmpty()) { yieldAll(fromJson.take(limit)); return@sequence }
        }
        if (Regex("(?m)^proxies:\\s*$").containsMatchIn(text)) {
            val fromYaml = yaml(text)
            if (fromYaml.isNotEmpty()) { yieldAll(fromYaml.take(limit)); return@sequence }
        }
        var header: List<String>? = null
        for (line in text.lineSequence()) {
            if (count >= limit) break
            val trimmed = line.trim()
            if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith("//") || trimmed.length > MAX_LINK) continue
            if (trimmed.contains("://")) {
                for (m in LINK.findAll(trimmed)) { yield(m.value.trimEnd('.', ';', ')', ']', '}')); count++ }
                continue
            }
            val cells = trimmed.split(',', ';', '\t').map { it.trim().trim('"') }
            if (header == null && cells.size >= 2 && cells.any { it.equals("port", true) }) { header = cells.map { it.lowercase() }; continue }
            val h = header
            if (h != null) {
                fun cell(vararg names: String) = names.firstNotNullOfOrNull { n -> h.indexOf(n).takeIf { it >= 0 }?.let { cells.getOrNull(it) } }.orEmpty()
                val protocol = Protocol.of(cell("protocol", "type", "scheme").substringBefore(' ')) ?: defaultProtocol
                build(protocol, cell("ip", "host", "address"), cell("port"), cell("username", "user", "login"), cell("password", "pass"))?.let { yield(it); count++ }
                continue
            }
            val token = trimmed.split(' ', '\t', ',', ';').first()
            val bare: String? = if (token.startsWith("[")) {
                build(defaultProtocol, token.substringAfter('[').substringBefore(']'), token.substringAfter("]:", ""), "", "")
            } else {
                val parts = token.split(':')
                when {
                    token.contains('@') -> defaultProtocol?.let { "${it.wire}://$token" }
                    parts.size == 2 -> build(defaultProtocol, parts[0], parts[1], "", "")
                    parts.size == 4 -> build(defaultProtocol, parts[0], parts[1], parts[2], parts[3])
                    cells.size >= 2 -> build(defaultProtocol, cells[0], cells[1], "", "")
                    else -> null
                }
            }
            if (bare != null) { yield(bare); count++ }
        }
    }

    private fun build(protocol: Protocol?, host: String, port: String, user: String, password: String): String? {
        if (protocol == null || !protocol.classic) return null
        val number = port.toIntOrNull() ?: return null
        if (number !in 1..65535 || !validHost(host)) return null
        return canonical(Proxy(protocol, host, number, user, password, ""))
    }

    private fun parseXrayJson(raw: String, sourceId: String, userProvided: Boolean): ServerRecord? = try {
        val parsed = XrayProfileParser.parse(raw)
        val protocol = Protocol.of(parsed.type.lowercase())
        val host = parsed.endpoint.substringBeforeLast(':').trim('[', ']')
        val port = parsed.endpoint.substringAfterLast(':', "").toIntOrNull() ?: 0
        val remarks = JSONObject(raw).optString("remarks")
        if (protocol == null || protocol.engine != Engine.XRAY || port !in 1..65535 || !validHost(host) || (!userProvided && privateLiteral(host))) null
        else ServerRecord(fingerprint = KeyBlocklistStore.fingerprint(raw), protocol = protocol, host = host.lowercase(), port = port,
            name = remarks.ifBlank { host }.take(120), link = raw, sourceId = sourceId, userProvided = userProvided)
    } catch (e: Exception) { null }

    private fun json(text: String, fallback: Protocol?): List<String> {
        val out = ArrayList<String>()
        fun walk(value: Any?, depth: Int) {
            if (depth > 6 || out.size >= 100_000) return
            when (value) {
                is JSONArray -> for (i in 0 until value.length()) walk(value.opt(i), depth + 1)
                is JSONObject -> {
                    // Полный конфиг Xray (так отдают подписки в JSON): из него берём только прокси-выход и название.
                    val outbounds = value.optJSONArray("outbounds")
                    if (outbounds != null) {
                        runCatching { XrayProfileParser.findProxyOutbound(outbounds) }.getOrNull()?.let { proxy ->
                            out += JSONObject().put("remarks", value.optString("remarks")).put("outbounds", JSONArray().put(proxy)).toString()
                        }
                        return
                    }
                    val direct = listOf("link", "url", "uri", "proxy").map { value.optString(it) }.firstOrNull { it.contains("://") }
                    if (direct != null) { out += direct; return }
                    val host = value.optString("ip").ifEmpty { value.optString("host").ifEmpty { value.optString("address") } }
                    val protocols = value.optJSONArray("protocols")
                    val scheme = value.optString("protocol").ifEmpty { value.optString("type").ifEmpty { protocols?.optString(0).orEmpty() } }
                    val built = build(Protocol.of(scheme) ?: fallback, host, value.optString("port"), value.optString("username"), value.optString("password"))
                    if (built != null) out += built else value.keys().forEach { walk(value.opt(it), depth + 1) }
                }
                is String -> if (value.contains("://")) out += value else {
                    build(fallback, value.substringBeforeLast(':'), value.substringAfterLast(':', ""), "", "")?.let { out += it }
                }
            }
        }
        walk(if (text.startsWith("[")) JSONArray(text) else JSONObject(text), 0)
        return out
    }

    /** Ограниченный разбор списка proxies в стиле Clash: только типы http и socks5. */
    private fun yaml(text: String): List<String> {
        val out = ArrayList<String>()
        var map = HashMap<String, String>()
        fun flush() {
            val type = when (map["type"]) { "socks5" -> Protocol.SOCKS5; "http" -> if (map["tls"] == "true") Protocol.HTTPS else Protocol.HTTP; else -> null }
            build(type, map["server"].orEmpty(), map["port"].orEmpty(), map["username"].orEmpty(), map["password"].orEmpty())?.let { out += it }
            map = HashMap()
        }
        fun put(pair: String) {
            if (':' in pair) map[pair.substringBefore(':').trim()] = pair.substringAfter(':').trim().trim('"', '\'')
        }
        for (line in text.lineSequence()) {
            val t = line.trim()
            if (t.startsWith("- ")) {
                flush()
                val body = t.removePrefix("- ").trim()
                if (body.startsWith("{")) body.removePrefix("{").removeSuffix("}").split(',').forEach(::put) else put(body)
            } else put(t)
        }
        flush()
        return out
    }
}

object Exporter {
    enum class Format(val title: String, val extension: String) {
        LINKS("Ссылки (TXT)", "txt"), HOST_PORT("IP:PORT", "txt"), URL("scheme://host:port", "txt"),
        CSV("CSV", "csv"), JSON("JSON", "json"), BASE64("Base64-подписка", "txt")
    }

    /** Без [includeSecrets] записи с учётными данными не попадают в ссылки, а колонки с секретами отсутствуют. */
    fun export(servers: List<ServerRecord>, format: Format, includeSecrets: Boolean): String {
        val safe = servers.filter { includeSecrets || !it.hasSecret }
        return when (format) {
            Format.LINKS -> safe.joinToString("\n") { it.link }
            Format.BASE64 -> ProxyClient.base64(safe.joinToString("\n") { it.link }.toByteArray(Charsets.UTF_8))
            Format.HOST_PORT -> servers.filter { it.protocol.classic }.joinToString("\n") { it.endpoint }
            Format.URL -> servers.filter { it.protocol.classic }.joinToString("\n") { "${it.protocol.wire}://${it.endpoint}" }
            Format.CSV -> "protocol,host,port,status,latency_ms,score,country,anonymity,https\n" + servers.joinToString("\n") {
                listOf(it.protocol.wire, it.host, it.port, it.status.name, it.latencyMs, it.score, csv(it.country), it.anonymity.name, it.https ?: "").joinToString(",")
            }
            Format.JSON -> JSONArray().also { array ->
                servers.forEach {
                    val o = JSONObject().put("protocol", it.protocol.wire).put("host", it.host).put("port", it.port)
                        .put("status", it.status.name).put("latencyMs", it.latencyMs).put("score", it.score).put("country", it.country)
                    if (includeSecrets) o.put("link", it.link)
                    array.put(o)
                }
            }.toString(2)
        }
    }

    private fun csv(value: String): String {
        val guarded = if (value.firstOrNull() in listOf('=', '+', '-', '@')) "'$value" else value
        return if (guarded.any { it == ',' || it == '"' || it == '\n' }) "\"" + guarded.replace("\"", "\"\"") + "\"" else guarded
    }
}
