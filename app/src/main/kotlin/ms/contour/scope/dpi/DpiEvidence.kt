package ms.contour.scope.dpi

/** A checked hostname is not the same evidence as a usable web page or video playback. */
object DpiEvidence {
    private const val YOUTUBE = "www.youtube.com"
    private val youtubeTransport = setOf(
        "youtu.be", "i.ytimg.com", "i9.ytimg.com", "yt3.ggpht.com",
        "youtubei.googleapis.com", "signaler-pa.youtube.com",
        "manifest.googlevideo.com", "redirector.googlevideo.com",
    )

    fun isMediaEdge(host: String): Boolean =
        host.startsWith("rr") && host.contains("---sn-") && host.endsWith(".googlevideo.com")

    fun isTransportTarget(host: String): Boolean = host in youtubeTransport || isMediaEdge(host)
    fun isYoutube(targets: Collection<String>) = YOUTUBE in targets

    /** For a known transport endpoint a complete HTTP refusal proves only HTTPS reachability.
     * A 200 on the YouTube website must include bytes; a redirect alone is not usable content. */
    fun meetsCriterion(result: DpiProbe.Result): Boolean = when {
        result.host == YOUTUBE -> result.ok && (result.status ?: 0) in 200..299 && result.bytes > 0
        isTransportTarget(result.host) -> result.httpReachable && result.stage != ProbeStage.BODY && result.stage != ProbeStage.RESPONSE
        else -> result.ok
    }

    /** Put the actual web entry and media edge first; distribute remaining samples. */
    fun quickSites(targets: List<String>, n: Int = 6): List<String> {
        val pinned = (listOfNotNull(targets.firstOrNull { it == YOUTUBE }, targets.firstOrNull { it == "youtubei.googleapis.com" }) +
            targets.filter(::isMediaEdge).take(2)).take(n.coerceAtLeast(0))
        val other = targets.filterNot { it in pinned }
        val left = (n - pinned.size).coerceAtLeast(0)
        val additional = if (left == 0) emptyList() else if (other.size <= left) other
            else (0 until left).map { other[it * other.size / left] }
        return (pinned + additional).distinct()
    }

    data class Assessment(val passed: Set<String>, val controlsOk: Boolean, val noRegression: Boolean,
        val websiteOk: Boolean, val mediaOk: Boolean, val qualified: Boolean,
        val apiOk: Boolean = false, val worstRate: Double = 0.0)

    /**
     * The same named SOCKS path is measured on every round. All baseline-good required
     * nodes must remain reachable. CDN edge roots prove transport only; never video playback.
     * Optional regional CDN hosts need not all resolve, but YouTube needs one real edge receipt.
     */
    fun assess(targets: List<String>, controls: List<String>, baselineGood: Set<String>,
               rounds: List<List<DpiProbe.Result>>, full: Boolean): Assessment {
        val targetSet = targets.toSet()
        val byRound = rounds.map { it.associateBy { r -> r.host } }
        fun stable(host: String, criterion: (DpiProbe.Result) -> Boolean): Boolean =
            byRound.isNotEmpty() && byRound.all { it[host]?.let(criterion) == true }
        val passed = targetSet.filterTo(mutableSetOf()) { stable(it, ::meetsCriterion) }
        val controlOk = controls.isNotEmpty() && controls.all { stable(it) { r -> r.ok } }
        val noRegression = baselineGood.filter { it in targetSet && !isMediaEdge(it) }.all { it in passed }
        val youtube = isYoutube(targetSet)
        val webOk = !youtube || YOUTUBE in passed
        val mediaOk = !youtube || passed.any(::isMediaEdge)
        val apiOk = !youtube || "youtubei.googleapis.com" !in targetSet || "youtubei.googleapis.com" in passed
        val worstRate = if (targetSet.isEmpty() || byRound.isEmpty()) 0.0 else byRound.minOf { row ->
            targetSet.count { host -> row[host]?.let(::meetsCriterion) == true }.toDouble() / targetSet.size
        }
        val essential = targetSet.filterNot(::isMediaEdge)
        val enough = essential.isNotEmpty() && essential.count { it in passed } * 5 >= essential.size * 4
        return Assessment(passed, controlOk, noRegression, webOk, mediaOk,
            full && rounds.size >= 2 && controlOk && noRegression && webOk && mediaOk && apiOk && enough, apiOk, worstRate)
    }

    /** A process instance and actual network, not just a reusable SOCKS port. */
    data class Stamp(val epoch: Long, val port: Int, val line: String, val network: String, val configKey: String) {
        fun matches(other: Stamp?): Boolean = network.isNotBlank() && this == other
    }

    /** A local process restart cannot change the already-created Android TUN. */
    fun reloadedSettings(bound: DpiConfig, draft: DpiConfig): DpiConfig =
        draft.copy(mode = bound.mode, port = bound.port, apps = bound.apps,
            dns = bound.dns, dnsAuto = bound.dnsAuto, ipv6 = bound.ipv6)

    fun interfaceChangePending(bound: DpiConfig, draft: DpiConfig): Boolean =
        bound.mode != draft.mode || bound.port != draft.port || (bound.isVpn &&
            (bound.apps != draft.apps || bound.dns != draft.dns || bound.dnsAuto != draft.dnsAuto || bound.ipv6 != draft.ipv6))

    // Configuration identity covers changes that alter tested process arguments or the
    // intended path. No actual user settings or network identifiers are written to logs.
    fun configKey(config: DpiConfig): String {
        val parts = listOf("byedpi-306b65-v5", config.mode, config.apps.sorted().joinToString("\u001f"),
            config.sni, config.hostsOnly.toString(), DpiSites.parse(config.hosts).sorted().joinToString("\u001f"),
            config.dns, config.dnsAuto.toString(), config.tcpFallback.toString(), config.ipv6.toString(), config.chainXray.toString())
        return java.security.MessageDigest.getInstance("SHA-256")
            .digest(parts.joinToString("\u0000").toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it.toInt() and 255) }
    }
}
