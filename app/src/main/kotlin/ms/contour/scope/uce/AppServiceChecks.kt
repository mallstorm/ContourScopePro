package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager

/** Only known public service endpoints: never send user secrets or private custom domains on a background check. */
internal data class ServiceTarget(val name: String, val url: String) {
    val host: String get() = java.net.URI(url).host
}
internal data class ServiceSample(val target: ServiceTarget, val code: Int?, val ms: Long, val at: Long) {
    val ok: Boolean get() = code != null && code in 200..299
    val text: String get() = "${target.name}: " + when {
        ok -> "HTTPS $code · $ms мс"
        code != null && code in 300..399 -> "переадресация $code"
        code != null -> "HTTP $code"
        else -> "нет ответа"
    }
}

internal object AppServiceChecks {
    private val known = listOf(
        listOf("com.openai.chatgpt") to ServiceTarget("ChatGPT", "https://chatgpt.com/"),
        listOf("com.google.android.apps.bard", "com.google.android.apps.gemini") to ServiceTarget("Gemini", "https://gemini.google.com/"),
        listOf("com.anthropic.claude") to ServiceTarget("Claude", "https://claude.ai/"),
        listOf("ai.x.grok", "com.xai.grok") to ServiceTarget("Grok", "https://grok.com/"),
        listOf("com.microsoft.copilot") to ServiceTarget("Copilot", "https://copilot.microsoft.com/"),
        listOf("com.google.android.youtube", "com.google.android.youtube.tv") to ServiceTarget("YouTube", "https://www.youtube.com/"),
        listOf("org.telegram.messenger", "org.telegram.messenger.web") to ServiceTarget("Telegram Web", "https://web.telegram.org/"),
        listOf("com.discord") to ServiceTarget("Discord", "https://discord.com/")
    )
    fun targets(route: AppRoute): List<ServiceTarget> = known.filter { (packages, _) ->
        route.packages.any { pkg -> pkg in packages }
    }.map { it.second }

    private fun siteTarget(route: AppRoute, target: ServiceTarget): Boolean =
        route.siteRuleActive && route.sites.any { d -> target.host.equals(d, true) || target.host.endsWith(".$d", true) }

    fun plan(cards: List<AppRoute>, main: List<List<String>>, sites: List<List<String>>): List<List<ServiceTarget>> {
        val byId = cards.associateBy { it.id }
        fun grouped(groups: List<List<String>>, isSite: Boolean) = groups.map { ids ->
            ids.mapNotNull { byId[it] }.flatMap { c -> targets(c).filter { siteTarget(c, it) == isSite } }.distinct()
        }
        return grouped(main, false) + grouped(sites, true)
    }

    fun networkKey(context: Context): String = runCatching {
        val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val binding = ScanNetworkBinding.select(cm) ?: return@runCatching ""
        networkKey(cm,binding)
    }.getOrDefault("")

    fun networkKey(cm:ConnectivityManager,binding:ScanNetworkBinding):String = runCatching {
        if(!binding.available())return@runCatching ""
        val n=binding.network
        val link = cm.getLinkProperties(n) ?: return@runCatching ""
        "${n.networkHandle}:${link.interfaceName}:${link.dnsServers.joinToString { it.hostAddress.orEmpty() }}:${link.linkAddresses.joinToString()}:${link.routes.joinToString()}"
    }.getOrDefault("")

    fun sample(via: Upstream, target: ServiceTarget): ServiceSample {
        val at = System.currentTimeMillis()
        val started = System.nanoTime()
        val code = runCatching { ProxyClient.fetch(via, target.url, 3500, maxBytes = 8192).code }.getOrNull()
        return ServiceSample(target, code, (System.nanoTime() - started) / 1_000_000, at)
    }
}

/** In-memory evidence, never a permanent or global claim of service access. */
internal object ServiceQuality {
    private const val FRESH = 15 * 60_000L
    private val samples = LinkedHashMap<Pair<Long, ServiceTarget>, ArrayDeque<ServiceSample>>()
    private var network = ""
    @Synchronized fun begin(key: String) { if (key != network) { samples.clear(); network = key } }
    @Synchronized fun next(key: String, id: Long, targets: List<ServiceTarget>, limit: Int = 2): List<ServiceTarget> =
        targets.sortedBy { if (key.isEmpty() || key != network) 0L else samples[id to it]?.lastOrNull()?.at ?: 0L }.take(limit)
    @Synchronized fun record(key: String, id: Long, result: ServiceSample) {
        if (key.isEmpty() || key != network || id == 0L) return
        val row = samples.getOrPut(id to result.target) { ArrayDeque() }
        row.addLast(result); while (row.size > 3) row.removeFirst()
        while (samples.size > 256) samples.remove(samples.keys.first())
    }
    @Synchronized fun preference(key: String, id: Long, targets: List<ServiceTarget>, now: Long = System.currentTimeMillis()): Int {
        if (key.isEmpty() || key != network || targets.isEmpty()) return 0
        // Positive evidence only. A service-side HTTP 403 or an untested route must not blacklist a server.
        return targets.sumOf { target ->
            val fresh = samples[id to target].orEmpty().filter { now - it.at in 0..FRESH }
            if (fresh.isEmpty()) 0 else {
                val good = fresh.filter { it.ok }
                if (good.isEmpty()) 0 else 1000 * good.size / fresh.size - (good.map { it.ms }.average().toInt() / 100).coerceAtMost(9)
            }
        }
    }
}
