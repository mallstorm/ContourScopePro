package pro.sitescope.app.uce

import org.json.JSONArray
import org.json.JSONObject
import pro.sitescope.app.XrayProfileParser
import java.net.InetAddress

/** Карточка приложения: через какой сервер идёт именно его трафик. */
data class AppRoute(val pkg: String, val label: String, val serverId: Long = 0, val enabled: Boolean = true)

object AppRoutes {
    const val MAX = 12
    private const val KEY = "approutes.v1"

    fun encode(routes: List<AppRoute>): String = JSONArray().also { a ->
        routes.forEach { a.put(JSONObject().put("pkg", it.pkg).put("label", it.label).put("server", it.serverId).put("enabled", it.enabled)) }
    }.toString()

    fun decode(text: String?): List<AppRoute> = runCatching {
        val a = JSONArray(text ?: "[]")
        (0 until a.length()).mapNotNull { i ->
            val o = a.getJSONObject(i)
            val pkg = o.optString("pkg")
            if (pkg.isEmpty()) null else AppRoute(pkg, o.optString("label", pkg), o.optLong("server"), o.optBoolean("enabled", true))
        }.distinctBy { it.pkg }.take(MAX)
    }.getOrDefault(emptyList())

    fun load(db: UceDatabase) = decode(db.setting(KEY))
    fun save(db: UceDatabase, routes: List<AppRoute>) = db.putSetting(KEY, encode(routes.distinctBy { it.pkg }.take(MAX)))

    private val secrets = listOf(
        Regex("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}") to "••••",
        Regex("(?<=://)[^/\\s@]+@") to "••••@",
        Regex("(?i)\\b(pass|password|auth|authorization|pbk|sid)([=: ]+)\\S+") to "$1$2••••")

    /** Убирает из строк журнала то, что похоже на учётные данные. */
    fun redact(line: String): String = secrets.fold(line) { text, (pattern, mask) -> pattern.replace(text, mask) }

    /** Протоколы, из которых Xray строит выход напрямую. Остальным нужен отдельный движок. */
    fun supported(protocol: Protocol) = protocol.engine == Engine.XRAY ||
        protocol == Protocol.HTTP || protocol == Protocol.HTTPS || protocol == Protocol.SOCKS5
}

/** Один выход Xray и приложения (UID), которые идут через него. */
data class AppExit(val tag: String, val outbound: JSONObject, val uids: List<Int>, val latencyMs: Long = -1)

/** Локальный вход самопроверки одного выхода: только 127.0.0.1 и только по случайному паролю. */
data class AppProbe(val port: Int, val user: String, val password: String)

/** Конфигурация Xray с собственным TUN: приложение определяется по UID каждого соединения. */
object AppRouteConfig {
    const val TUN_TAG = "app-tun"
    const val DNS_OUT = "app-dns-out"
    const val BLOCK = "app-block"
    const val VPN_DNS = "10.10.16.2"
    const val MTU = 1500

    fun outbound(server: ServerRecord, address: InetAddress?): JSONObject {
        require(AppRoutes.supported(server.protocol)) { "${server.protocol.title} пока не поддерживается в карточках приложений" }
        require(server.link.isNotEmpty()) { "Секрет сервера недоступен (Keystore)" }
        if (server.engine == Engine.XRAY) {
            val parsed = XrayProfileParser.parse(server.link)
            val full = parsed.fullConfig
            val outbound = JSONObject((if (full == null) parsed.outbound else XrayProfileParser.findProxyOutbound(full.getJSONArray("outbounds"))).toString())
            val stream = outbound.optJSONObject("streamSettings")
            require(stream?.optJSONObject("sockopt")?.optString("dialerProxy").isNullOrEmpty() && !outbound.has("proxySettings")) {
                "Профиль с цепочкой серверов в карточках пока не поддерживается"
            }
            return outbound
        }
        val up = Upstream.fromLink(server.link, address)
        val entry = JSONObject().put("address", address?.hostAddress ?: up.host).put("port", up.port)
        if (up.user.isNotEmpty()) entry.put("users", JSONArray().put(JSONObject().put("user", up.user).put("pass", up.password)))
        val out = JSONObject().put("protocol", if (server.protocol == Protocol.SOCKS5) "socks" else "http")
            .put("settings", JSONObject().put("servers", JSONArray().put(entry)))
        // Сертификат HTTPS-прокси проверяется по имени сервера, даже если соединение идёт на проверенный IP.
        if (server.protocol == Protocol.HTTPS) out.put("streamSettings", JSONObject().put("network", "tcp").put("security", "tls")
            .put("tlsSettings", JSONObject().put("serverName", up.host)))
        return out
    }

    /** Адрес DNS-over-HTTPS, закреплённый за выходом с этим номером. */
    fun dnsUrl(index: Int) = if (index % 2 == 0) "https://1.1.1.1/dns-query" else "https://8.8.8.8/dns-query"

    fun build(exits: List<AppExit>, probes: List<AppProbe> = emptyList(), logLevel: String = "warning"): String {
        require(exits.isNotEmpty()) { "Нет ни одной включённой карточки с сервером" }
        val uids = exits.flatMap { it.uids }
        require(uids.size == uids.distinct().size) { "Приложения с общим системным идентификатором должны идти через один сервер" }

        val outbounds = JSONArray()
        exits.forEach { outbounds.put(JSONObject(it.outbound.toString()).put("tag", it.tag)) }
        outbounds.put(JSONObject().put("tag", DNS_OUT).put("protocol", "dns"))
        outbounds.put(JSONObject().put("tag", BLOCK).put("protocol", "blackhole"))

        val rules = JSONArray()
        fun rule() = JSONObject().put("type", "field")
        fun tags(tag: String) = JSONArray().put(tag)
        // DNS приложений запрашивает система, поэтому он обрабатывается встроенным DNS Xray через DoH.
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("port", "53").put("outboundTag", DNS_OUT))
        // QUIC (UDP 443) блокируется: многие прокси не передают UDP, а браузеры и так умеют работать по TCP.
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("network", "udp").put("port", "443").put("outboundTag", BLOCK))
        val servers = JSONArray()
        // DNS-сервер на каждый выход: отказ одного прокси не оставляет остальные приложения без DNS.
        // Xray опрашивает их по порядку, поэтому первым стоит выход с наименьшей измеренной задержкой.
        val dnsOrder = (0 until maxOf(2, exits.size)).sortedBy { i -> exits[i % exits.size].latencyMs.let { if (it < 0) Long.MAX_VALUE else it } }
        for (i in dnsOrder) {
            servers.put(JSONObject().put("address", dnsUrl(i)).put("tag", "app-dns-$i"))
            rules.put(rule().put("inboundTag", tags("app-dns-$i")).put("outboundTag", exits[i % exits.size].tag))
        }
        val inbounds = JSONArray().put(JSONObject().put("tag", TUN_TAG).put("port", 0).put("protocol", "tun")
            .put("settings", JSONObject().put("name", "tun0").put("MTU", MTU)))
        probes.take(exits.size).forEachIndexed { i, probe ->
            inbounds.put(JSONObject().put("tag", "app-probe-$i").put("listen", "127.0.0.1").put("port", probe.port).put("protocol", "socks")
                .put("settings", JSONObject().put("auth", "password").put("udp", false)
                    .put("accounts", JSONArray().put(JSONObject().put("user", probe.user).put("pass", probe.password)))))
            rules.put(rule().put("inboundTag", tags("app-probe-$i")).put("outboundTag", exits[i].tag))
        }
        exits.forEach { exit ->
            rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("process", JSONArray(exit.uids.map { it.toString() }))
                .put("outboundTag", exit.tag))
        }
        // «Частный DNS»: проверка встроенного адреса отклоняется (Android перейдёт на порт 53), заданный сервер идёт через первый выход.
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("ip", tags(VPN_DNS)).put("outboundTag", BLOCK))
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("port", "853").put("outboundTag", exits.first().tag))
        // Всё, что не удалось отнести к приложению, не выходит наружу.
        rules.put(rule().put("network", "tcp,udp").put("outboundTag", BLOCK))

        return JSONObject()
            .put("log", JSONObject().put("loglevel", logLevel))
            .put("stats", JSONObject())
            .put("policy", JSONObject().put("system", JSONObject().put("statsOutboundUplink", true).put("statsOutboundDownlink", true)))
            // Устаревший не более часа ответ DNS отдаётся сразу и обновляется в фоне.
            .put("dns", JSONObject().put("servers", servers).put("queryStrategy", "UseIPv4")
                .put("serveStale", true).put("serveExpiredTTL", 3600))
            // Перехват домена отключён: определение приложения требует исходного IP назначения.
            .put("inbounds", inbounds)
            .put("outbounds", outbounds)
            .put("routing", JSONObject().put("domainStrategy", "AsIs").put("rules", rules))
            .toString()
    }
}
