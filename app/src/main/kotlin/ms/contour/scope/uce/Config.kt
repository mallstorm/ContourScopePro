package ms.contour.scope.uce

/** Настройки UCE хранятся в той же базе. */
class UceConfig(private val db: UceDatabase, private val cipher: SecretCipher) {
    private fun text(key: String, default: String = "") = db.setting(key) ?: default
    private fun int(key: String, default: Int) = db.setting(key)?.toIntOrNull() ?: default
    private fun bool(key: String, default: Boolean) = db.setting(key)?.toBooleanStrictOrNull() ?: default
    fun put(key: String, value: Any) = db.putSetting(key, value.toString())

    var performance: Performance
        get() = runCatching { Performance.valueOf(text("scan.performance")) }.getOrDefault(Performance.BALANCED)
        set(v) = put("scan.performance", v.name)
    var customProxy: Int get() = int("scan.custom.proxy", 24).coerceIn(1, 96); set(v) = put("scan.custom.proxy", v)
    var customXray: Int get() = int("scan.custom.xray", 4).coerceIn(1, 12); set(v) = put("scan.custom.xray", v)
    var scanDirect: Boolean get() = bool("scan.physical", true); set(v) = put("scan.physical", v)
    var timeoutMs: Int get() = int("scan.timeout", 6000).coerceIn(2000, 20000); set(v) = put("scan.timeout", v)
    var scanProtocols: Set<Protocol>
        get() = text("scan.protocols").split(',').mapNotNull { n -> Protocol.entries.firstOrNull { it.name == n } }.toSet()
        set(v) = put("scan.protocols", v.joinToString(",") { it.name })

    val limits: ScanLimits get() = performance.let {
        if (it == Performance.CUSTOM) ScanLimits(4, customProxy, customXray, maxOf(1, customXray / 2), tcp = maxOf(32, customProxy).coerceAtMost(64)) else ScanLimits.of(it)
    }

    var mode: UceMode
        get() = runCatching { UceMode.valueOf(text("conn.mode")) }.getOrDefault(UceMode.PROXY)
        set(v) = put("conn.mode", v.name)
    /** Пароль локального ретранслятора VPN; хранится зашифрованным и не меняется, чтобы не плодить профили. */
    val relayPassword: String get() = synchronized(this) {
        val saved = runCatching { cipher.open(text("relay.secret")) }.getOrNull()
        saved?.takeIf { it.length >= 16 } ?: java.util.UUID.randomUUID().toString().replace("-", "").also { put("relay.secret", cipher.seal(it)) }
    }

    var lastServerId: Long get() = text("conn.last").toLongOrNull() ?: 0; set(v) = put("conn.last", v)

    var connection: ConnectionSettings
        get() = ConnectionSettings(
            SelectionRules(
                country = text("rule.country"),
                protocol = Protocol.entries.firstOrNull { it.name == text("rule.protocol") },
                favoritesOnly = bool("rule.favorites", false), maxLatencyMs = int("rule.latency", 0).toLong(),
                requireHttps = bool("rule.https", true), minScore = int("rule.score", 0),
                minAnonymity = runCatching { Anonymity.valueOf(text("rule.anonymity")) }.getOrDefault(Anonymity.UNKNOWN)),
            runCatching { RotationMode.valueOf(text("conn.rotation")) }.getOrDefault(RotationMode.FAILOVER),
            ReservePool.size(int("conn.reserve", ReservePool.DEFAULT_SIZE)), int("conn.rotation.minutes", 5).coerceIn(1, 1440))
        set(v) = db.transaction {
            put("rule.country", v.rules.country); put("rule.protocol", v.rules.protocol?.name ?: ""); put("rule.favorites", v.rules.favoritesOnly)
            put("rule.latency", v.rules.maxLatencyMs); put("rule.https", v.rules.requireHttps); put("rule.score", v.rules.minScore)
            put("rule.anonymity", v.rules.minAnonymity.name); put("conn.rotation", v.rotation.name); put("conn.reserve", v.reserveSize)
            put("conn.rotation.minutes", v.rotationMinutes)
        }

    var gateway: GatewayConfig
        get() = GatewayConfig(int("gw.http", 10808), int("gw.socks", 10809), bool("gw.lan", false), text("gw.user"),
            text("gw.password").let { if (it.isEmpty()) "" else runCatching { cipher.open(it) }.getOrDefault("") })
        set(v) = db.transaction {
            put("gw.http", v.httpPort.coerceIn(1024, 65535)); put("gw.socks", v.socksPort.coerceIn(1024, 65535)); put("gw.lan", v.lan)
            put("gw.user", v.user); put("gw.password", if (v.password.isEmpty()) "" else cipher.seal(v.password))
        }

    /** Восстанавливать подключение, если Android завершил процесс. */
    var restoreConnection: Boolean get() = bool("conn.restore", false); set(v) = put("conn.restore", v)
    /** Подключение, которое пользователь не отключал; null — восстанавливать нечего. */
    var wantedMode: UceMode?
        get() = UceMode.entries.firstOrNull { it.name == text("conn.wanted") }
        set(v) = put("conn.wanted", v?.name ?: "")

    var backgroundRecheck: Boolean get() = bool("bg.recheck", false); set(v) = put("bg.recheck", v)
    var customTargets: List<TestTarget> get() = TargetManager.fromJson(db.setting("targets.custom")); set(v) = put("targets.custom", TargetManager.toJson(v))
    var disabledTargets: Set<String> get() = text("targets.disabled").split(',').filter { it.isNotEmpty() }.toSet(); set(v) = put("targets.disabled", v.joinToString(","))
    var registryUrl: String get() = text("registry.url"); set(v) = put("registry.url", v.trim())
    var registryKey: String get() = text("registry.key"); set(v) = put("registry.key", v.trim())
}
