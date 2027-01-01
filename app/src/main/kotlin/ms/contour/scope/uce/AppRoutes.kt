package ms.contour.scope.uce

import org.json.JSONArray
import org.json.JSONObject
import ms.contour.scope.XrayProfileParser
import java.net.InetAddress

data class AppRef(val pkg: String, val label: String)

/** Карточка: одно или несколько приложений и их общий путь в сеть. [pkg] и [label] — первое приложение. */
data class AppRoute(
    val pkg: String, val label: String, val serverId: Long = 0, val enabled: Boolean = true,
    /** Запасные серверы карточки по порядку. */
    val reserve: List<Long> = emptyList(),
    /** Когда свои серверы не отвечают, брать замену из общего резерва UCE. */
    val autoReserve: Boolean = true,
    val anyCountry: Boolean = false,
    /** Писать трафик этого приложения в файл, пока идёт запись. */
    val record: Boolean = false,
    /** Расшифровывать HTTPS этого приложения сертификатом ContourScope. */
    val decrypt: Boolean = false,
    /** Сайты, которые идут не так, как всё приложение, а через [siteServer]. */
    val sites: List<String> = emptyList(),
    val siteServer: Long = 0,
    /** Менять отмеченные серверы по очереди каждые столько минут; 0 — только при сбое. */
    val rotateMinutes: Int = 0,
    /** Остальные приложения карточки: настройки у них общие с первым. */
    val extra: List<AppRef> = emptyList(),
    /** Постоянное имя карточки, когда оно не совпадает с [pkg]: первое приложение можно убрать. */
    val key: String = "",
    /** Узлы, которые приложениям карточки запрещено открывать (реклама, слежка). Поддомены входят. */
    val blocked: List<String> = emptyList(),
    val smartDns: AppSmartDns? = null,
    /** Правила и предустановленный фильтр принадлежат пакету, не карточке. */
    val blockedByApp: Map<String, List<String>> = emptyMap(),
    val knownAdsByApp: Set<String> = emptySet(),
    /** Старый общий список нескольких приложений нельзя автоматически приписать одному из них. */
    val legacyAdsAmbiguous: Boolean = false,
    /** Fresh identity for each added application or explicit reset; legacy existing cards use a stable scope. */
    val adSessions: Map<String, String> = emptyMap()
) {
    val id: String get() = key.ifEmpty { pkg }
    val apps: List<AppRef> get() = listOf(AppRef(pkg, label)) + extra
    val packages: List<String> get() = apps.map { it.pkg }
    val title: String get() = when (val n = apps.size) {
        1 -> label
        2 -> "$label, ${extra[0].label}"
        else -> "$label +${n - 1}"
    }
    /** Старый список одного приложения уже действовал только на него; смешанный остаётся для явного переноса. */
    fun migrateAds(): AppRoute {
        val valid = packages.toSet()
        val sessions = adSessions.filterKeys { it in valid }
        val clean = blockedByApp.filterKeys { it in valid }.mapValues { (_, hosts) -> AppRoutes.parseBlocked(hosts.joinToString(" ")) }.filterValues { it.isNotEmpty() }
        val legacy = AppRoutes.parseBlocked(blocked.joinToString(" "))
        val ambiguous = legacyAdsAmbiguous || packages.size > 1
        return if (legacy.isNotEmpty() && !ambiguous)
            copy(blocked = emptyList(), blockedByApp = clean + (pkg to (clean[pkg].orEmpty() + legacy).distinct().take(AppRoutes.MAX_SITES)), knownAdsByApp = knownAdsByApp.intersect(valid), legacyAdsAmbiguous = false, adSessions = sessions)
        else copy(blocked = legacy, blockedByApp = clean, knownAdsByApp = knownAdsByApp.intersect(valid), legacyAdsAmbiguous = legacy.isNotEmpty() && ambiguous, adSessions = sessions)
    }

    fun adScope(pkg: String): AppAdScope? = pkg.takeIf { it in packages }?.let { AppAdScope(it, adSessions[it] ?: "legacy") }
    // Stored/decoded models are already normalized; rendering a frame must not parse every rule.
    fun manualAds(pkg: String): List<String> =
        if (blocked.isNotEmpty() && !legacyAdsAmbiguous && packages.size == 1) migrateAds().blockedByApp[pkg].orEmpty()
        else blockedByApp[pkg].orEmpty()
    fun resetAds(pkg: String): AppRoute {
        val current = migrateAds()
        if (pkg !in current.packages) return current
        return current.copy(blockedByApp = current.blockedByApp - pkg, knownAdsByApp = current.knownAdsByApp - pkg,
            adSessions = current.adSessions + (pkg to AppAdScope.newEpoch()),
            blocked = if (current.packages.size == 1) emptyList() else current.blocked,
            legacyAdsAmbiguous = current.packages.size > 1 && current.legacyAdsAmbiguous)
    }
    fun effectiveAds(pkg: String): List<String> = (manualAds(pkg) + if (pkg in knownAdsByApp) AdDomains.knownAdRoots() else emptyList()).distinct().sorted()
    fun withManualAds(pkg: String, hosts: Collection<String>): AppRoute {
        val current = migrateAds()
        if (pkg !in current.packages) return current
        val next = AppRoutes.parseBlocked(hosts.joinToString(" "))
        return current.copy(blockedByApp = if (next.isEmpty()) current.blockedByApp - pkg else current.blockedByApp + (pkg to next))
    }
    fun withKnownAds(pkg: String, enabled: Boolean): AppRoute {
        val current = migrateAds()
        if (pkg !in current.packages) return current
        return current.copy(knownAdsByApp = if (enabled) current.knownAdsByApp + pkg else current.knownAdsByApp - pkg)
    }
    fun assignLegacyAds(pkg: String): AppRoute {
        val current = migrateAds()
        if (pkg !in current.packages || current.blocked.isEmpty()) return current
        val merged = (current.manualAds(pkg) + current.blocked).distinct()
        if (merged.size > AppRoutes.MAX_SITES) return current
        return current.withManualAds(pkg, merged).copy(blocked = emptyList(), legacyAdsAmbiguous = false)
    }

    /** Та же карточка с другим составом; имя карточки сохраняется. */
    fun withApps(list: List<AppRef>): AppRoute {
        val first = list.first()
        val current = migrateAds()
        val nextPackages = list.map { it.pkg }
        val added = nextPackages.filter { it !in current.packages }
        return current.copy(pkg = first.pkg, label = first.label, extra = list.drop(1), key = if (id == first.pkg) "" else id,
            smartDns = smartDns?.forPackages(nextPackages),
            adSessions = current.adSessions.filterKeys { it in nextPackages } + added.associateWith { AppAdScope.newEpoch() }).migrateAds()
    }

    val direct: Boolean get() = smartDns != null || serverId == AppRoutes.DIRECT
    val effectiveServerId: Long get() = if (smartDns != null) AppRoutes.DIRECT else serverId
    val assigned: Boolean get() = serverId > 0 || direct
    /** «Напрямую» бывает только основным: запасные и автозамена не переводят приложение на прямой выход и обратно. */
    fun chain(): List<Long> = if (direct) listOf(AppRoutes.DIRECT)
        else (listOf(serverId) + reserve).filter { it > 0 }.distinct().take(1 + AppReserve.BACKUPS)
    val siteRuleActive: Boolean get() = sites.isNotEmpty() && (siteServer > 0 || siteServer == AppRoutes.DIRECT) && siteServer != serverId
}

object AppRoutes {
    /** Приложение может быть только в одной карточке: остаётся первое вхождение. Пустые карточки пропадают. */
    fun normalize(routes: List<AppRoute>): List<AppRoute> {
        val seen = HashSet<String>()
        val ids = HashSet<String>()
        return routes.mapNotNull { card ->
            val apps = card.apps.filter { seen.add(it.pkg) }
            if (apps.isEmpty()) return@mapNotNull null
            val updated = (if (apps.size == card.apps.size) card else card.withApps(apps)).migrateAds()
            val next = updated.copy(smartDns = updated.smartDns?.forPackages(updated.packages))
            if (ids.add(next.id)) next else next.copy(key = freeId(next.pkg, ids).also { ids.add(it) })
        }
    }

    private fun freeId(pkg: String, taken: Set<String>) = if (pkg !in taken) pkg else generateSequence(2) { it + 1 }.map { "$pkg#$it" }.first { it !in taken }

    fun addApps(routes: List<AppRoute>, cardId: String, added: List<AppRef>): List<AppRoute> {
        val used = routes.flatMap { it.packages }.toSet()
        val fresh = added.distinctBy { it.pkg }.filter { it.pkg !in used }
        return routes.map { if (it.id == cardId) it.withApps(it.apps + fresh) else it }
    }

    /** Новые карточки: общая на все выбранные приложения или по одной на каждое. */
    fun newCards(routes: List<AppRoute>, chosen: List<AppRef>, together: Boolean): List<AppRoute> {
        val used = routes.flatMap { it.packages }.toSet()
        val fresh = chosen.distinctBy { it.pkg }.filter { it.pkg !in used }
        val ids = routes.map { it.id }.toMutableSet()
        return (if (together && fresh.isNotEmpty()) listOf(fresh) else fresh.map { listOf(it) }).map { group ->
            val id = freeId(group.first().pkg, ids).also { ids.add(it) }
            AppRoute(group.first().pkg, group.first().label, extra = group.drop(1), key = if (id == group.first().pkg) "" else id,
                adSessions = group.associate { it.pkg to AppAdScope.newEpoch() })
        }
    }

    /** Убирает приложение из карточки; карточка без приложений удаляется. */
    fun removeApp(routes: List<AppRoute>, cardId: String, pkg: String): List<AppRoute> = routes.mapNotNull { card ->
        if (card.id != cardId || pkg !in card.packages) card else card.apps.filter { it.pkg != pkg }.takeIf { it.isNotEmpty() }?.let {
            // The old ambiguous shared list cannot be attributed once a member was removed.
            val current = card.migrateAds()
            current.withApps(it).copy(blocked = emptyList(), legacyAdsAmbiguous = false)
        }
    }

    /** Выносит приложение в отдельную карточку с теми же настройками, сразу после прежней. */
    fun splitApp(routes: List<AppRoute>, cardId: String, pkg: String): List<AppRoute> = routes.flatMap { card ->
        val app = card.apps.firstOrNull { it.pkg == pkg }
        if (card.id != cardId || app == null || card.apps.size < 2) listOf(card) else {
            val id = freeId(pkg, routes.map { it.id }.toSet())
            val current = card.migrateAds()
            listOf(current.withApps(current.apps - app), current.copy(pkg = app.pkg, label = app.label, extra = emptyList(), key = if (id == pkg) "" else id,
                smartDns = card.smartDns?.forPackages(listOf(app.pkg)), blocked = emptyList(), legacyAdsAmbiguous = false).migrateAds())
        }
    }

    /** Выход без внешнего сервера: трафик приложения идёт обычной сетью телефона. */
    const val DIRECT = -1L
    const val MAX_SITES = 100
    val ROTATE_CHOICES = listOf(0, 10, 15, 30, 60, 120, 180, 360)

    /** Домены из свободного текста: без схемы, пути и «*.». IP-адреса и мусор отбрасываются. */
    fun parseSites(text: String): List<String> = text.split(',', ' ', '\n', '\r', '\t', ';').mapNotNull { token ->
        val host = token.trim().lowercase().substringAfter("://").substringBefore('/').substringBefore('?').substringBefore(':')
            .removePrefix("*.").trim('.')
        val ascii = runCatching { java.net.IDN.toASCII(host) }.getOrNull() ?: return@mapNotNull null
        ascii.takeIf { it.length in 3..253 && '.' in it && it.all { c -> c in 'a'..'z' || c.isDigit() || c == '.' || c == '-' || c == '_' } &&
            !it.all { c -> c.isDigit() || c == '.' } }
    }.distinct().take(MAX_SITES)
    fun parseBlocked(text: String): List<String> =
        (parseSites(text) + text.split(',', ' ', '\n', '\r', '\t', ';').map { it.trim().trim('[', ']') }
            .filter { it.isNotEmpty() && it.length <= 45 && (
                it.split('.').let { parts -> parts.size == 4 && parts.all { part -> part.isNotEmpty() && part.all(Char::isDigit) && (part.toIntOrNull() ?: -1) in 0..255 } } ||
                ':' in it && it.all { ch -> ch in "abcdefABCDEF0123456789:." } &&
                    runCatching { InetAddress.getByName(it) is java.net.Inet6Address }.getOrDefault(false)
                ) })
            .distinct().take(MAX_SITES)

    private const val KEY = "approutes.v1"

    fun encode(routes: List<AppRoute>): String = JSONArray().also { a ->
        routes.map { it.migrateAds() }.forEach { a.put(JSONObject().put("pkg", it.pkg).put("label", it.label).put("server", it.serverId).put("enabled", it.enabled)
            .put("reserve", JSONArray(it.reserve)).put("auto", it.autoReserve).put("anyCountry", it.anyCountry)
            .put("record", it.record).put("decrypt", it.decrypt).put("sites", JSONArray(it.sites)).put("siteServer", it.siteServer).put("rotate", it.rotateMinutes).put("id", it.key).put("blocked", JSONArray(it.blocked))
            .put("blockedByApp", JSONObject().also { obj -> it.blockedByApp.toSortedMap().forEach { (pkg, hosts) -> obj.put(pkg, JSONArray(hosts)) } })
            .put("knownAdsByApp", JSONArray(it.knownAdsByApp.sorted())).put("legacyAdsAmbiguous", it.legacyAdsAmbiguous)
            .put("adSessions", JSONObject(it.adSessions.toSortedMap()))
            .put("smartDns", it.smartDns?.let { dns -> JSONObject().put("provider", dns.providerId).put("domains", JSONArray(dns.domains))
                .also { obj -> dns.automaticDomains?.let { automatic -> obj.put("automatic", automatic) } } })
            .put("apps", JSONArray(it.extra.map { app -> JSONObject().put("pkg", app.pkg).put("label", app.label) }))) }
    }.toString()

    fun decode(text: String?): List<AppRoute> = runCatching {
        val a = JSONArray(text ?: "[]")
        (0 until a.length()).mapNotNull { i ->
            val o = a.getJSONObject(i)
            val pkg = o.optString("pkg")
            val backups = o.optJSONArray("reserve")
            val sites = o.optJSONArray("sites")
            if (pkg.isEmpty()) null else AppRoute(pkg, o.optString("label", pkg), o.optLong("server"), o.optBoolean("enabled", true),
                if (backups == null) emptyList() else (0 until backups.length()).map { backups.getLong(it) }.take(AppReserve.BACKUPS),
                o.optBoolean("auto", true), o.optBoolean("anyCountry", false), o.optBoolean("record"), o.optBoolean("decrypt"),
                if (sites == null) emptyList() else parseSites((0 until sites.length()).joinToString(" ") { sites.getString(it) }),
                o.optLong("siteServer"), o.optInt("rotate").takeIf { it in ROTATE_CHOICES } ?: 0,
                o.optJSONArray("apps")?.let { list -> (0 until list.length()).mapNotNull { n ->
                    val app = list.getJSONObject(n)
                    app.optString("pkg").takeIf { it.isNotEmpty() }?.let { AppRef(it, app.optString("label", it)) }
                } } ?: emptyList(), o.optString("id"),
                o.optJSONArray("blocked")?.let { list -> parseBlocked((0 until list.length()).joinToString(" ") { list.getString(it) }) } ?: emptyList(),
                o.optJSONObject("smartDns")?.let { dns ->
                    val names = dns.optJSONArray("domains")
                    AppSmartDns.parse(dns.optString("provider"), if (names == null) "" else
                        (0 until names.length()).joinToString(" ") { names.optString(it) },
                        if (dns.has("automatic") && !dns.isNull("automatic")) dns.optBoolean("automatic") else null)
                },
                o.optJSONObject("blockedByApp")?.let { obj ->
                    obj.keys().asSequence().mapNotNull { name -> obj.optJSONArray(name)?.let { rows ->
                        name to parseBlocked((0 until rows.length()).joinToString(" ") { rows.optString(it) }) } }.toMap()
                } ?: emptyMap(),
                o.optJSONArray("knownAdsByApp")?.let { rows -> (0 until rows.length()).map { rows.optString(it) }.toSet() } ?: emptySet(),
                o.optBoolean("legacyAdsAmbiguous"),
                o.optJSONObject("adSessions")?.let { obj -> obj.keys().asSequence().mapNotNull { name ->
                    obj.optString(name).takeIf { AppAdScope.validEpoch(it) }?.let { name to it } }.toMap() } ?: emptyMap())
        }.let(::normalize)
    }.getOrDefault(emptyList())

    private const val PROTECT = "approutes.protect"
    /** Защита от прямого выхода: при сбое туннель остаётся поднятым и приложения карточек без сети. */
    fun protect(db: UceDatabase) = db.setting(PROTECT) != "0"
    fun setProtect(db: UceDatabase, value: Boolean) = db.putSetting(PROTECT, if (value) "1" else "0")

    fun load(db: UceDatabase) = decode(db.setting(KEY))
    fun save(db: UceDatabase, routes: List<AppRoute>) {
        val previous = load(db)
        val next = normalize(routes)
        db.putSetting(KEY, encode(next))
        AppDomains.retire(removedAdScopes(previous, next))
    }
    internal fun removedAdScopes(previous: List<AppRoute>, next: List<AppRoute>): Set<AppAdScope> {
        fun scopes(cards: List<AppRoute>) = cards.flatMap { card -> card.packages.mapNotNull(card::adScope) }.toSet()
        return scopes(previous) - scopes(next)
    }

    private val secrets = listOf(
        Regex("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}") to "••••",
        Regex("(?<=://)[^/\\s@]+@") to "••••@",
        Regex("(?i)\\b(pass|password|auth|authorization|pbk|sid)([=: ]+)\\S+") to "$1$2••••")

    /** Убирает из строк журнала то, что похоже на учётные данные. */
    fun redact(line: String): String = secrets.fold(line) { text, (pattern, mask) -> pattern.replace(text, mask) }

    private val SECRET_KEYS = setOf("id", "uuid", "password", "pass", "user", "publickey", "shortid", "privatekey", "psk", "auth", "spiderx", "email")

    /** Структура выхода без секретов: по ней видно, чем настройки отличаются от других клиентов. */
    fun describe(node: Any?): Any? = when (node) {
        is JSONObject -> JSONObject().also { out -> node.keys().forEach { k -> out.put(k, if (k.lowercase() in SECRET_KEYS) "••••" else describe(node.opt(k))) } }
        is org.json.JSONArray -> org.json.JSONArray().also { a -> for (i in 0 until node.length()) a.put(describe(node.opt(i))) }
        else -> node
    }

    /** Протоколы, к которым Xray идёт через локальный посредник [AppRelays]. */
    fun relayed(protocol: Protocol) = protocol.engine == Engine.SINGBOX || protocol == Protocol.SOCKS4 || protocol == Protocol.SOCKS4A

    /** Карточки используют Xray или локальный посредник; OpenVPN пока зависит от возможностей конкретной сборки sing-box. */
    fun supported(protocol: Protocol) = protocol != Protocol.OPENVPN

    /**
     * SOCKS4 не передаёт имена сайтов. Расшифровка меняет адрес назначения на имя, и его узнал бы
     * обычный DNS телефона, поэтому такое сочетание не запускается.
     */
    fun worksWithDecrypt(protocol: Protocol) = protocol != Protocol.SOCKS4

    /**
     * Годится ли сервер приложению. Приложениям нужен HTTPS, поэтому прокси должен пройти проверку HTTPS:
     * ответа на обычный HTTP мало. Свой ещё не проверенный прокси не отсеивается.
     */
    fun usable(server: ServerRecord) = supported(server.protocol) &&
        when (server.protocol.engine) {
            Engine.XRAY -> true
            Engine.SINGBOX -> server.userProvided && server.https != false
            Engine.NATIVE -> server.https == true || server.userProvided && server.https == null
        }
}

/** Один выход Xray и приложения (UID), которые идут через него. */
data class AppExit(
    val tag: String, val outbound: JSONObject, val uids: List<Int>, val latencyMs: Long = -1,
    val decrypt: Boolean = false,
    /** Сайты, которые у приложений этого выхода идут через выход [sitesVia]. */
    val sites: List<String> = emptyList(), val sitesVia: String = "",
    /** Узлы, которые приложениям выхода закрыты. */
    val blocked: List<String> = emptyList(),
    val smartDns: Boolean = false,
    val serverId: Long = 0,
    val quicVerified: Boolean = false,
    val cloudWarp: Boolean = false,
    val warpTransport: String = ""
) {
    /** Only unfiltered direct traffic has an intrinsically UDP-capable path.
     * For protected, local DPI or unverified proxy routes, stay on TCP until real UDP/443 evidence is available. */
    val quicAllowed: Boolean get() = (direct || quicVerified) && !dead && !smartDns && !decrypt && sites.isEmpty() && blocked.isEmpty()
    /** Выход без пригодного сервера: приложения остаются в туннеле и не получают сеть. */
    val dead: Boolean get() = outbound.optString("protocol") == "blackhole"
    /** Выход без внешнего сервера. */
    val direct: Boolean get() = outbound.optString("protocol") == "freedom"

    companion object {
        fun blocked(tag: String, uids: List<Int>) = AppExit(tag, JSONObject().put("protocol", "blackhole"), uids)
        /** Имена разрешает DNS ядра, поэтому «свои адреса» действуют и без сервера. */
        fun directOutbound(): JSONObject = JSONObject().put("protocol", "freedom").put("settings", JSONObject().put("domainStrategy", "UseIPv4"))
    }
}

/** Пути сертификата расшифровки и локальные порты перехвата для каждого выхода, где она включена. */
data class MitmSetup(val certificate: String, val key: String, val keyLog: String, val ports: Map<String, Pair<Int, Int>>)

/** Общие настройки, действующие во всех карточках: «свои адреса», DNS пользователя и расшифровка. */
data class AppRouteOptions(
    val hosts: Map<String, List<String>> = emptyMap(),
    val dns: List<String> = emptyList(),
    val mitm: MitmSetup? = null,
    val smartDns: List<AppSmartDnsRuntime> = emptyList()
)

/** Локальный вход самопроверки одного выхода: только 127.0.0.1 и только по случайному паролю. */
data class AppProbe(val port: Int, val user: String, val password: String, val transport:String = "")

/** Конфигурация Xray с собственным TUN: приложение определяется по UID каждого соединения. */
object AppRouteConfig {
    const val TUN_TAG = "app-tun"
    const val DNS_OUT = "app-dns-out"
    const val BLOCK = "app-block"
    private const val SMART_DNS = "app-smart-dns"
    private const val SMART_DNS_DIRECT = "app-smart-dns-direct"
    internal fun smartDnsExitTag(index: Int) = if (index == 0) SMART_DNS_DIRECT else "$SMART_DNS_DIRECT-$index"
    private fun smartTag(index: Int) = if (index == 0) SMART_DNS else "$SMART_DNS-$index"

    private fun validateSmartDns(smart: List<AppSmartDnsRuntime>) {
        require(smart.map { it.policy.providerId }.distinct().size == smart.size) { "Повторяющийся провайдер Smart DNS" }
        require(AppSmartDns.policyConflict(smart.map { it.policy }) == null) { "Конфликт доменных зон Smart DNS" }
    }
    const val VPN_DNS = "10.10.16.2"
    const val MTU = 1500

    /** [relay] — вход локального посредника; обязателен для [AppRoutes.relayed]. */
    fun outbound(server: ServerRecord, address: InetAddress?, relay: AppProbe? = null): JSONObject {
        require(AppRoutes.supported(server.protocol)) { "${server.protocol.title} пока не поддерживается в карточках приложений" }
        require(server.link.isNotEmpty()) { "Секрет сервера недоступен (Keystore)" }
        if (server.engine == Engine.XRAY) {
            val parsed = XrayProfileParser.parse(server.link)
            val full = parsed.fullConfig
            val outbound = JSONObject((if (full == null) parsed.outbound else XrayProfileParser.findProxyOutbound(full.getJSONArray("outbounds"))).toString())
            ms.contour.scope.XrayTlsPolicy.normalizeOutbound(outbound)
            val stream = outbound.optJSONObject("streamSettings")
            require(stream?.optJSONObject("sockopt")?.optString("dialerProxy").isNullOrEmpty() && !outbound.has("proxySettings")) {
                "Профиль с цепочкой серверов в карточках пока не поддерживается"
            }
            if (address != null && server.host.any { it.isLetter() }) pinAddress(outbound, server.host, address.hostAddress ?: return outbound)
            return outbound
        }
        if (AppRoutes.relayed(server.protocol)) {
            val local = requireNotNull(relay) { "${server.protocol.title} работает только через локальный посредник" }
            return JSONObject().put("protocol", "socks").put("settings", JSONObject().put("servers", JSONArray().put(
                JSONObject().put("address", "127.0.0.1").put("port", local.port)
                    .put("users", JSONArray().put(JSONObject().put("user", local.user).put("pass", local.password))))))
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

    /**
     * Имя сервера профиля Xray заменяется проверенным адресом, а само имя остаётся в TLS, заголовке Host и authority.
     * Иначе ядро искало бы адрес сервера через собственный DNS, который идёт через этот же сервер: соединение зависает.
     */
    fun pinAddress(outbound: JSONObject, host: String, ip: String) {
        val settings = outbound.optJSONObject("settings") ?: return
        val holder = settings.optJSONArray("vnext")?.optJSONObject(0) ?: settings.optJSONArray("servers")?.optJSONObject(0) ?: settings
        if (!holder.optString("address").equals(host, ignoreCase = true)) return
        holder.put("address", ip)
        val stream = outbound.optJSONObject("streamSettings") ?: JSONObject().also { outbound.put("streamSettings", it) }
        fun section(name: String) = stream.optJSONObject(name) ?: JSONObject().also { stream.put(name, it) }
        fun fill(box: JSONObject, key: String) { if (box.optString(key).isEmpty()) box.put(key, host) }
        when (stream.optString("security")) {
            "tls" -> fill(section("tlsSettings"), "serverName")
            "reality" -> fill(section("realitySettings"), "serverName")
        }
        when (stream.optString("network")) {
            "ws" -> section("wsSettings").let { ws -> if (ws.optJSONObject("headers")?.optString("Host").isNullOrEmpty()) fill(ws, "host") }
            // Для Reality authority остаётся как в профиле: так ведёт себя и v2rayNG.
            "grpc" -> if (stream.optString("security") != "reality") fill(section("grpcSettings"), "authority")
            "xhttp", "splithttp" -> fill(section("xhttpSettings"), "host")
            "httpupgrade" -> fill(section("httpupgradeSettings"), "host")
        }
    }

    /** Адрес DNS-over-HTTPS, закреплённый за выходом с этим номером. */
    fun dnsUrl(index: Int) = if (index % 2 == 0) "https://1.1.1.1/dns-query" else "https://8.8.8.8/dns-query"

    /**
     * DNS пользователя, пригодные внутри туннеля. Варианты «+local» ходят мимо правил маршрутизации и выдали бы
     * запросы напрямую, поэтому переводятся в обычные.
     */
    fun userDns(servers: List<String>): List<String> = servers.mapNotNull { raw ->
        val value = ms.contour.scope.XrayDnsPolicy.insideTunnel(raw)
        when {
            value.startsWith("https://") || value.startsWith("tcp://") -> value
            value.matches(Regex("[0-9]{1,3}(\\.[0-9]{1,3}){3}")) -> value
            ':' in value && value.all { it.isDigit() || it in 'a'..'f' || it in 'A'..'F' || it == ':' } -> value
            else -> null
        }
    }

    /** Через сервер обычный DNS идёт по TCP: многие прокси не передают UDP. */
    private fun dnsAddress(custom: List<String>, index: Int, direct: Boolean): String {
        if (custom.isEmpty()) return dnsUrl(index)
        val value = custom[index % custom.size]
        return when {
            "://" in value || direct -> value
            ':' in value -> "tcp://[$value]"
            else -> "tcp://$value"
        }
    }

    /** DNS ядра задан один раз. Через какой выход идёт каждое из этих мест, решают заменяемые правила. */
    private const val DNS_SLOTS = 4

    private fun rule() = JSONObject().put("type", "field")
    private fun tags(tag: String) = JSONArray().put(tag)
    private fun domains(list: List<String>) = JSONArray(list.map { "domain:$it" })

    fun digest(text: String): String = java.security.MessageDigest.getInstance("SHA-256").digest(text.toByteArray())
        .take(6).joinToString("") { "%02x".format(it) }

    /**
     * Метка выхода описывает его содержимое: пока сервер, расшифровка и сайты прежние, выход и его соединения
     * не трогаются. До этого в [exit] меткой стоит номер сервера. Список приложений в метку не входит.
     */
    fun named(exit: AppExit, kind: String) = exit.copy(tag = "app-$kind-" +
        digest(listOf(exit.outbound.toString(), exit.decrypt, exit.sites, exit.sitesVia, exit.blocked, exit.tag).joinToString("|")))

    /**
     * Неизменная часть: туннель, закрытый выход по умолчанию и DNS. Ядро запускается с ней один раз,
     * а всё о карточках добавляется и убирается на ходу по [plan].
     */
    fun base(options: AppRouteOptions = AppRouteOptions(), logLevel: String = "warning"): String {
        val custom = userDns(options.dns)
        val servers = JSONArray()
        // Обычный DNS пользователя всегда идёт по TCP: он работает и напрямую, и через прокси.
        val smart = options.smartDns
        validateSmartDns(smart)
        smart.forEachIndexed { index, resolver ->
            val entry = JSONObject().put("address", resolver.doh).put("tag", smartTag(index))
            if (resolver.policy.domains.isNotEmpty()) entry.put("domains", domains(resolver.policy.domains)).put("skipFallback", true)
            servers.put(entry)
        }
        if (smart.none { it.policy.domains.isEmpty() }) {
            repeat(DNS_SLOTS) { i -> servers.put(JSONObject().put("address", dnsAddress(custom, i, false)).put("tag", "app-dns-$i")) }
        }
        val dns = JSONObject().put("servers", servers).put("queryStrategy", "UseIPv4")
            // Устаревший не более часа ответ DNS отдаётся сразу и обновляется в фоне.
            .put("serveStale", true).put("serveExpiredTTL", 3600)
        if (smart.isNotEmpty()) {
            dns.put("disableFallbackIfMatch", true).put("serveStale", false)
        }
        if (options.hosts.isNotEmpty()) dns.put("hosts", JSONObject().also { h ->
            options.hosts.filterKeys { host -> smart.none { it.policy.covers(host) } }.forEach { (name, list) -> h.put(name, if (list.size == 1) list.first() else JSONArray(list)) }
        })
        // Имя сайта читается только для выбора пути (routeOnly): адрес назначения остаётся прежним,
        // иначе Android не смог бы назвать приложение соединения.
        val tun = JSONObject().put("tag", TUN_TAG).put("port", 0).put("protocol", "tun")
            .put("settings", JSONObject().put("name", "tun0").put("MTU", MTU))
            .put("sniffing", JSONObject().put("enabled", true).put("destOverride", JSONArray().put("http").put("tls")).put("routeOnly", true))
        // Первый выход — закрытый: он получает всё, для чего в этот миг нет правила.
        val outbounds = JSONArray().put(JSONObject().put("tag", BLOCK).put("protocol", "blackhole"))
            .put(JSONObject().put("tag", DNS_OUT).put("protocol", "dns"))
        return JSONObject()
            .put("log", JSONObject().put("loglevel", logLevel))
            .put("stats", JSONObject())
            .put("policy", JSONObject().put("system", JSONObject().put("statsOutboundUplink", true).put("statsOutboundDownlink", true)))
            .put("dns", dns)
            .put("inbounds", JSONArray().put(tun))
            .put("outbounds", outbounds)
            .put("routing", JSONObject().put("domainStrategy", "AsIs")
                .put("rules", JSONArray().put(rule().put("network", "tcp,udp").put("outboundTag", BLOCK))))
            .toString()
    }

    /** Выходы, входы и правила для нынешних карточек. Одинаковая метка всегда означает одинаковое содержимое. */
    fun plan(exits: List<AppExit>, probes: List<AppProbe> = emptyList(), options: AppRouteOptions = AppRouteOptions(),
             siteExits: List<AppExit> = emptyList()): AppPlan {
        require(exits.isNotEmpty()) { "Нет ни одной включённой карточки с сервером" }
        val uids = exits.flatMap { it.uids }
        require(uids.size == uids.distinct().size) { "Приложения с общим системным идентификатором должны идти через один сервер" }

        val outbounds = LinkedHashMap<String, JSONObject>()
        val inbounds = LinkedHashMap<String, JSONObject>()
        fun exitOut(tag: String, json: JSONObject) { outbounds[tag] = JSONObject(json.toString()).put("tag", tag) }
        (exits + siteExits).forEach { exitOut(it.tag, it.outbound) }
        val all = (exits + siteExits).associateBy { it.tag }
        val decrypting = exits.filter { it.decrypt && !it.dead }
        require(decrypting.isEmpty() || options.mitm != null) { "Нет сертификата расшифровки" }

        val rules = JSONArray()
        validateSmartDns(options.smartDns)
        if (options.smartDns.isNotEmpty()) {
            require(exits.any { it.smartDns } && exits.filter { it.smartDns }.all { it.direct && !it.decrypt })
                { "Smart DNS требует прямой выход без расшифровки" }
            require(options.smartDns.none { it.policy.domains.isEmpty() } || (exits.all { it.smartDns } && siteExits.isEmpty()))
                { "Для смешанных маршрутов Smart DNS нужны явные домены" }
            // Every named DNS client dispatches via the direct physical connection. Domain matching is in DNS,
            // not in packet UID rules, because Android shares its DNS cache across routed applications.
            options.smartDns.indices.forEach { index ->
                val tag = smartDnsExitTag(index)
                exitOut(tag, JSONObject().put("protocol", "freedom"))
                rules.put(rule().put("inboundTag", tags(smartTag(index))).put("outboundTag", tag))
            }
            rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("port", "853").put("outboundTag", BLOCK))
        }
        // DNS приложений запрашивает система, поэтому он обрабатывается встроенным DNS Xray через DoH.
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("port", "53").put("outboundTag", DNS_OUT))
        // Preserve the global QUIC guard for proxy-only configurations. In mixed mode
        // use a per-UID guard so explicitly unrestricted direct routes can use HTTP/3.
        val mixedQuic = exits.any { it.uids.isNotEmpty() && it.quicAllowed }
        if (!mixedQuic) rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("network", "udp").put("port", "443").put("outboundTag", BLOCK))
        // Android не говорит, чей это DNS-запрос. Пока есть карточки с сервером, напрямую DNS не идёт никогда:
        // даже если все их серверы отказали, запросы упираются в закрытый выход.
        val proxied = exits.filter { !it.direct }
        val pool = (if (proxied.isEmpty()) exits else proxied).filter { !it.dead }
            .sortedBy { e -> if (e.latencyMs < 0) Long.MAX_VALUE else e.latencyMs }
        // У DNS собственные копии выходов: при смене сервера обрываются и прежние соединения DNS.
        val dnsTags = (0 until DNS_SLOTS).map { i ->
            if (pool.isEmpty()) BLOCK else {
                val exit = pool[i % pool.size]
                "app-dns-via-$i-${digest(exit.outbound.toString())}".also { exitOut(it, exit.outbound) }
            }
        }
        dnsTags.forEachIndexed { i, tag -> rules.put(rule().put("inboundTag", tags("app-dns-$i")).put("outboundTag", tag)) }

        val checked = exits + siteExits
        probes.take(checked.size).forEachIndexed { i, probe ->
            val tag = "app-probe-${checked[i].tag}"
            inbounds[tag] = JSONObject().put("tag", tag).put("listen", "127.0.0.1").put("port", probe.port).put("protocol", "socks")
                .put("settings", JSONObject().put("auth", "password").put("udp", false)
                    .put("accounts", JSONArray().put(JSONObject().put("user", probe.user).put("pass", probe.password))))
            rules.put(rule().put("inboundTag", tags(tag)).put("outboundTag", checked[i].tag))
        }
        // Расшифровка: приложение → вход с сертификатом «Контур» → повторное шифрование с проверкой настоящего
        // сертификата сайта → ретранслятор → выход карточки. Схема та же, что в vpn/Mitm.
        decrypting.forEach { exit ->
            val mitm = options.mitm!!
            val (mitmPort, relayPort) = mitm.ports.getValue(exit.tag)
            val entry = "${exit.tag}-mitm"
            val relay = "${exit.tag}-relay"
            inbounds[entry] = JSONObject().put("tag", entry).put("listen", "127.0.0.1").put("port", mitmPort).put("protocol", "dokodemo-door")
                .put("settings", JSONObject().put("network", "tcp").put("port", 443).put("followRedirect", true))
                .put("streamSettings", JSONObject().put("security", "tls").put("tlsSettings", JSONObject().put("alpn", JSONArray().put("http/1.1"))
                    .put("masterKeyLog", mitm.keyLog)
                    .put("certificates", JSONArray().put(JSONObject().put("usage", "issue").put("certificateFile", mitm.certificate).put("keyFile", mitm.key)))))
            inbounds[relay] = JSONObject().put("tag", relay).put("listen", "127.0.0.1").put("port", relayPort).put("protocol", "dokodemo-door")
                .put("settings", JSONObject().put("address", "127.0.0.1").put("port", 443).put("network", "tcp"))
                .put("sniffing", JSONObject().put("enabled", true).put("destOverride", JSONArray().put("tls")).put("routeOnly", false))
            exitOut("${exit.tag}-to-mitm", JSONObject().put("protocol", "freedom")
                .put("settings", JSONObject().put("redirect", "127.0.0.1:$mitmPort")))
            exitOut("${exit.tag}-reencrypt", JSONObject().put("protocol", "freedom")
                .put("settings", JSONObject().put("redirect", "127.0.0.1:$relayPort"))
                .put("streamSettings", JSONObject().put("security", "tls").put("tlsSettings",
                    JSONObject().put("serverName", "fromMitm").put("alpn", JSONArray().put("fromMitm")))))
            rules.put(rule().put("inboundTag", tags(entry)).put("outboundTag", "${exit.tag}-reencrypt"))
            if (exit.sites.isNotEmpty() && exit.sitesVia in all) rules.put(rule().put("inboundTag", tags(relay))
                .put("domain", domains(exit.sites)).put("outboundTag", exit.sitesVia))
            rules.put(rule().put("inboundTag", tags(relay)).put("outboundTag", exit.tag))
        }
        val ownAddresses = options.hosts.values.flatten().distinct()
            .filter { it != "0.0.0.0" && it != "::" && !it.startsWith("127.") }.take(500)
        exits.filter { it.uids.isNotEmpty() }.forEach { exit ->
            val uidList = JSONArray(exit.uids.map { it.toString() })
            fun appRule() = rule().put("inboundTag", tags(TUN_TAG)).put("process", uidList)
            if (mixedQuic && !exit.quicAllowed) rules.put(appRule().put("network", "udp").put("port", "443").put("outboundTag", BLOCK))
            val blockedAddresses = exit.blocked.filter(ProxyClient::isIpLiteral)
            val blockedDomains = exit.blocked - blockedAddresses.toSet()
            if (blockedDomains.isNotEmpty()) rules.put(appRule().put("domain", domains(blockedDomains)).put("outboundTag", BLOCK))
            if (blockedAddresses.isNotEmpty()) rules.put(appRule().put("ip", JSONArray(blockedAddresses)).put("outboundTag", BLOCK))
            if (exit.decrypt && !exit.dead) {
                // Сайты со «своим адресом» идут мимо расшифровки, иначе подмена адреса потерялась бы.
                if (ownAddresses.isNotEmpty()) rules.put(appRule().put("ip", JSONArray(ownAddresses)).put("outboundTag", exit.tag))
                rules.put(appRule().put("network", "tcp").put("port", "443").put("outboundTag", "${exit.tag}-to-mitm"))
            }
            if (exit.sites.isNotEmpty() && exit.sitesVia in all) rules.put(appRule().put("domain", domains(exit.sites)).put("outboundTag", exit.sitesVia))
            rules.put(appRule().put("outboundTag", exit.tag))
        }
        // «Частный DNS»: проверка встроенного адреса отклоняется (Android перейдёт на порт 53), заданный сервер идёт через выход DNS.
        rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("ip", tags(VPN_DNS)).put("outboundTag", BLOCK))
        if (options.smartDns.isEmpty()) rules.put(rule().put("inboundTag", tags(TUN_TAG)).put("port", "853").put("outboundTag", dnsTags.first()))
        // Всё, что не удалось отнести к приложению, не выходит наружу.
        rules.put(rule().put("network", "tcp,udp").put("outboundTag", BLOCK))
        return AppPlan(outbounds, inbounds, JSONObject().put("domainStrategy", "AsIs").put("rules", rules))
    }

    /** Полная конфигурация одним куском: то, что получается в ядре после [base] и [plan]. */
    fun build(exits: List<AppExit>, probes: List<AppProbe> = emptyList(), logLevel: String = "warning",
              options: AppRouteOptions = AppRouteOptions(), siteExits: List<AppExit> = emptyList()): String {
        val plan = plan(exits, probes, options, siteExits)
        val root = JSONObject(base(options, logLevel))
        plan.outbounds.values.forEach { root.getJSONArray("outbounds").put(it) }
        plan.inbounds.values.forEach { root.getJSONArray("inbounds").put(it) }
        return root.put("routing", plan.routing).toString()
    }
}

/** Заменяемая на ходу часть конфигурации: метка → выход или локальный вход, и все правила. */
class AppPlan(val outbounds: LinkedHashMap<String, JSONObject>, val inbounds: LinkedHashMap<String, JSONObject>, val routing: JSONObject)

/** Что изменилось у приложений после применения: чьи прежние соединения надо оборвать. */
object AppDiff {
    /** [before] и [after]: системный идентификатор приложения → метка его выхода. */
    fun moved(before: Map<Int, String>, after: Map<Int, String>): List<Int> = before.filter { after[it.key] != it.value }.keys.sorted()
}
