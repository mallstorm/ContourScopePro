package ms.contour.scope.uce

import android.content.Context
import android.os.SystemClock
import libv2ray.CoreController
import ms.contour.scope.diagnostics.BlockingProbe
import java.net.InetAddress

/** No durable permissions: evidence belongs to the actual core, exit and physical network. */
internal class QuicEvidenceCache {
    private data class Sample(val at: Long, val ms: Long?)
    private var owner: Any? = null
    private var key = ""
    private val samples = LinkedHashMap<String, Sample>()
    @Synchronized fun resetFor(core: Any?, network: String) {
        if (core !== owner || key != network || key.isBlank()) {
            owner = core; key = network; samples.clear()
        }
    }
    @Synchronized fun valid(tag: String, now: Long): Boolean =
        key.isNotBlank() && owner != null && samples[tag]?.let { it.ms != null && now - it.at in 0 until 300_000L } == true
    @Synchronized fun due(tags: List<String>, now: Long): String? =
        tags.filter { tag -> samples[tag]?.let { now - it.at !in 0 until (if (it.ms == null) 180_000L else 240_000L) } ?: true }
            .minByOrNull { samples[it]?.at ?: Long.MIN_VALUE }
    @Synchronized fun record(core: Any, network: String, tag: String, now: Long, ms: Long?) {
        if (core !== owner || network != key || network.isBlank()) return
        samples[tag] = Sample(now, ms?.takeIf { it >= 0 })
        while (samples.size > 100) samples.remove(samples.keys.first())
    }
}

/**
 * One bounded probe per health round, using the existing native core and exact
 * exit. Failed UDP verification never makes working TCP look like a bad proxy.
 */
internal class RemoteQuicEvidence {
    private val cache = QuicEvidenceCache()
    private fun key(context: Context) = AppServiceChecks.networkKey(context)
    private fun eligible(exit: AppExit): Boolean {
        if (exit.direct || exit.dead || exit.smartDns || exit.decrypt || exit.sites.isNotEmpty() || exit.blocked.isNotEmpty()) return false
        if (exit.outbound.optString("protocol") !in setOf("vless", "vmess", "trojan", "shadowsocks", "socks")) return false
        val settings = exit.outbound.optJSONObject("settings") ?: return false
        val node = settings.optJSONArray("vnext")?.optJSONObject(0) ?: settings.optJSONArray("servers")?.optJSONObject(0) ?: settings
        val address = node.optString("address")
        // The WARP relay is owned, authenticated and must prove Cloudflare egress before this real QUIC probe.
        if (exit.cloudWarp) return exit.outbound.optString("protocol") == "socks" &&
            address == "127.0.0.1" && (node.optJSONArray("users")?.length() ?: 0) > 0
        // No local DPI, local relay, loopback or unresolved user destination.
        return ProxyClient.isIpLiteral(address) && runCatching { BlockingProbe.isPublic(InetAddress.getByName(address)) }.getOrDefault(false)
    }
    fun apply(context: Context, core: CoreController?, exits: List<AppExit>): List<AppExit> {
        cache.resetFor(core, key(context))
        val now = SystemClock.elapsedRealtime()
        return exits.map { exit -> exit.copy(quicVerified = eligible(exit) && cache.valid(exit.tag, now)) }
    }
    fun check(context: Context, core: CoreController?, exits: List<AppExit>, results: Map<Int, ExitCheck>): Boolean {
        val network = key(context); cache.resetFor(core, network)
        val now = SystemClock.elapsedRealtime()
        // Revoke before testing if the connection or network changed or proof expired.
        if (exits.any { it.quicVerified && (!eligible(it) || !cache.valid(it.tag, now)) }) return true
        if (core == null || network.isBlank()) return false
        val candidates = exits.filterIndexed { i, exit -> eligible(exit) && results[i]?.ok == true }.map { it.tag }
        val tag = cache.due(candidates, now) ?: return false
        val ms = runCatching { core.probeQuicOutbound(tag) }.getOrNull()?.takeIf { it >= 0L }
        if (Thread.currentThread().isInterrupted || key(context) != network) {
            cache.resetFor(core, key(context))
            return exits.any { it.quicVerified }
        }
        cache.record(core, network, tag, SystemClock.elapsedRealtime(), ms)
        return exits.any { it.quicVerified != (eligible(it) && cache.valid(it.tag, SystemClock.elapsedRealtime())) }
    }
}
