package ms.contour.scope.uce

import java.security.MessageDigest

/** Протокол записи. [engine] — чем реально можно подключиться; разбор URI сам по себе поддержкой не считается. */
enum class Protocol(val wire: String, val title: String, val engine: Engine, val classic: Boolean) {
    HTTP("http", "HTTP / CONNECT", Engine.NATIVE, true),
    HTTPS("https", "HTTPS-прокси (TLS)", Engine.NATIVE, true),
    SOCKS4("socks4", "SOCKS4", Engine.NATIVE, true),
    SOCKS4A("socks4a", "SOCKS4a", Engine.NATIVE, true),
    SOCKS5("socks5", "SOCKS5", Engine.NATIVE, true),
    VLESS("vless", "VLESS", Engine.XRAY, false),
    VMESS("vmess", "VMess", Engine.XRAY, false),
    TROJAN("trojan", "Trojan", Engine.XRAY, false),
    SHADOWSOCKS("ss", "Shadowsocks", Engine.XRAY, false),
    HYSTERIA2("hysteria2", "Hysteria2", Engine.SINGBOX, false),
    TUIC("tuic", "TUIC", Engine.SINGBOX, false),
    WIREGUARD("wireguard", "WireGuard", Engine.SINGBOX, false),
    WARP_MASQUE("warpmasque", "Cloudflare WARP · MASQUE", Engine.SINGBOX, false),
    ANYTLS("anytls", "AnyTLS", Engine.SINGBOX, false),
    OPENVPN("openvpn", "OpenVPN (экспериментально)", Engine.SINGBOX, false);

    companion object {
        fun of(scheme: String): Protocol? = when (val s = scheme.lowercase()) {
            "socks", "socks5h" -> SOCKS5
            "hy2" -> HYSTERIA2
            "wg" -> WIREGUARD
            "shadowsocks" -> SHADOWSOCKS
            "httpproxy" -> HTTP
            else -> entries.firstOrNull { it.wire == s }
        }
    }
}

enum class Engine(val title: String) { NATIVE("Встроенный клиент"), XRAY("Xray"), SINGBOX("sing-box") }

enum class ServerStatus(val title: String) {
    UNTESTED("Не проверен"), QUEUED("В очереди"), CHECKING("Проверяется"), REACHABLE("Отвечает"),
    VERIFIED("Работает"), SLOW("Медленный"), DEGRADED("Нестабилен"), TEMP_UNAVAILABLE("Временно недоступен"),
    DEAD("Мёртвый"), INCONCLUSIVE("Не определено"), QUARANTINED("Карантин"), BLOCKLISTED("Чёрный список");

    val working: Boolean get() = this == VERIFIED || this == SLOW || this == DEGRADED
}

enum class Anonymity(val title: String) { UNKNOWN("Неизвестно"), TRANSPARENT("Transparent"), ANONYMOUS("Anonymous"), ELITE("Elite") }

enum class LatencyClass(val title: String) {
    NONE("—"), EXCELLENT("Excellent"), FAST("Fast"), NORMAL("Normal"), SLOW("Slow"), VERY_SLOW("Very Slow");

    companion object {
        fun of(ms: Long) = when {
            ms < 0 -> NONE; ms <= 200 -> EXCELLENT; ms <= 500 -> FAST; ms <= 1000 -> NORMAL; ms <= 2500 -> SLOW; else -> VERY_SLOW
        }
    }
}

/** Результат одной проверки. INCONCLUSIVE означает «причина не в сервере» и статистику не ухудшает. */
enum class Outcome { SUCCESS, FAILURE, REACHABLE_ONLY, INCONCLUSIVE }

data class CheckResult(
    val outcome: Outcome,
    val latencyMs: Long = -1,
    val reason: String = "",
    val https: Boolean? = null,
    val exitIp: String = "",
    val country: String = "",
    val anonymity: Anonymity = Anonymity.UNKNOWN,
    val at: Long = System.currentTimeMillis(),
    /** Проверять этот адрес небезопасно: например, публичный список указывает внутрь устройства или сети. */
    val quarantine: Boolean = false
)

data class ServerRecord(
    val id: Long = 0,
    val fingerprint: String,
    val protocol: Protocol,
    val host: String,
    val port: Int,
    val name: String = "",
    /** Полная ссылка профиля. Для записей с учётными данными в базе хранится только в зашифрованном виде. */
    val link: String,
    val sourceId: String = "",
    /** true — адрес явно задан пользователем: разрешены локальные и частные сети. */
    val userProvided: Boolean = false,
    val discoveredAt: Long = System.currentTimeMillis(),
    val checkedAt: Long = 0,
    val successAt: Long = 0,
    val aliveSince: Long = 0,
    val nextCheckAt: Long = 0,
    val status: ServerStatus = ServerStatus.UNTESTED,
    val latencyMs: Long = -1,
    val medianMs: Long = -1,
    val checks: Int = 0,
    val successes: Int = 0,
    val failureStreak: Int = 0,
    val firstFailureAt: Long = 0,
    val recentLatencies: List<Long> = emptyList(),
    val country: String = "",
    val exitIp: String = "",
    val https: Boolean? = null,
    val anonymity: Anonymity = Anonymity.UNKNOWN,
    val score: Int = 0,
    val favorite: Boolean = false,
    val reserve: Boolean = false,
    val blocked: Boolean = false,
    val lastError: String = ""
) {
    val engine: Engine get() = protocol.engine
    val endpoint: String get() = (if (host.contains(':')) "[$host]" else host) + ":" + port
    val successRate: Int get() = if (checks == 0) 0 else successes * 100 / checks
    val hasSecret: Boolean get() = Fingerprint.hasSecret(protocol, link)
}

object Fingerprint {
    fun sha256(text: String): String = MessageDigest.getInstance("SHA-256").digest(text.toByteArray(Charsets.UTF_8))
        .joinToString("") { "%02x".format(it.toInt() and 0xff) }

    fun proxy(protocol: Protocol, host: String, port: Int, user: String, password: String): String =
        sha256(listOf(protocol.wire, host.lowercase().trimEnd('.'), port.toString(), user, password).joinToString("\u0000"))

    fun hasSecret(protocol: Protocol, link: String): Boolean = !protocol.classic || link.substringAfter("://").substringBefore('#').contains('@')

    /** Строка для журналов и диагностики: учётные данные никогда не выводятся. */
    fun mask(link: String): String {
        val scheme = link.substringBefore("://", "profile")
        val rest = link.substringAfter("://", "").substringBefore('#').substringBefore('?')
        return if (rest.contains('@')) "$scheme://••••@" + rest.substringAfterLast('@')
        else if (Protocol.of(scheme)?.classic == true) "$scheme://$rest" else "$scheme://••••"
    }
}
