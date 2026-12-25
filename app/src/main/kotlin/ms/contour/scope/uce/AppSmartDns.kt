package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.smartdns.SmartDnsClient

/** A DNS policy for the per-app tunnel; it is not a SOCKS or Xray server. */
data class AppSmartDns(
    val providerId: String,
    val domains: List<String> = emptyList(),
    /** null: legacy saved policy; true: use package presets; false: explicit manual scope. */
    val automaticDomains: Boolean? = null
) {
    companion object {
        val chatGpt = listOf("chatgpt.com", "openai.com", "oaistatic.com", "oaiusercontent.com")
        val gemini = listOf("gemini.google.com", "aistudio.google.com", "generativelanguage.googleapis.com")
        val claude = listOf("claude.ai", "claude.com", "anthropic.com")
        val grok = listOf("grok.com", "x.ai")
        val copilot = listOf("copilot.microsoft.com", "githubcopilot.com")

        private val packagePresets = mapOf(
            "com.openai.chatgpt" to chatGpt,
            "com.google.android.apps.bard" to gemini,
            "com.google.android.apps.gemini" to gemini,
            "com.anthropic.claude" to claude,
            "ai.x.grok" to grok,
            "com.xai.grok" to grok,
            "com.microsoft.copilot" to copilot
        )

        /** Match exact installed package identifiers, never arbitrary app labels or broad DNS suffixes. */
        fun suggestedDomains(packages: List<String>): List<String> =
            packages.flatMap { packagePresets[it].orEmpty() }.distinct().sorted()

        fun initialAutomatic(initial: AppSmartDns?, packages: List<String>): Boolean =
            initial?.automaticDomains ?: (suggestedDomains(packages).isNotEmpty() && initial?.domains.orEmpty().isEmpty())

        fun parse(provider: String, domains: String, automaticDomains: Boolean? = null): AppSmartDns? =
            provider.takeIf { it.matches(Regex("[a-zA-Z0-9._-]{1,72}")) && it != "comss-one" }
                ?.let { AppSmartDns(it, AppRoutes.parseSites(domains).sorted(), automaticDomains) }

        private fun enabled(routes: List<AppRoute>) = routes.filter { it.enabled && it.assigned }

        fun conflict(routes: List<AppRoute>): String? {
            val active = enabled(routes)
            val smart = active.mapNotNull { it.smartDns }
            if (smart.isEmpty()) return null
            if (smart.any { it.automaticDomains == true && it.domains.isEmpty() })
                return "Smart DNS: для неизвестного приложения укажите домены в расширенных настройках."
            policyConflict(smart)?.let { return it }
            if (smart.any { it.domains.isEmpty() } &&
                (active.any { it.smartDns == null } || smart.any { it.domains.isNotEmpty() }))
                return "Для совмещения с другими маршрутами укажите домены в каждой карточке Smart DNS."
            if (active.any { it.smartDns != null && it.decrypt })
                return "Smart DNS: выключите расшифровку HTTPS в карточке Smart DNS."
            return null
        }

        /** The Android DNS resolver has no source-app UID. A domain suffix has exactly one provider.
         * Same-provider zones can overlap; different providers may not claim the same suffix or a child.
         */
        fun policyConflict(policies: List<AppSmartDns>): String? {
            for (i in policies.indices) for (j in i + 1 until policies.size) {
                val a = policies[i]; val b = policies[j]
                if (a.providerId == b.providerId) continue
                if (a.domains.isEmpty() || b.domains.isEmpty())
                    return "Для разных Smart DNS задайте отдельные домены; режим всех доменов допускает только одного провайдера."
                for (x in a.domains) for (y in b.domains) {
                    if (x.equals(y, true) || x.endsWith(".$y", true) || y.endsWith(".$x", true))
                        return "Smart DNS: домены $x и $y пересекаются у ${a.providerId} и ${b.providerId}. Укажите один DNS для этой зоны."
                }
            }
            return null
        }

        fun activePolicies(routes: List<AppRoute>): List<AppSmartDns> {
            require(conflict(routes) == null)
            return enabled(routes).mapNotNull { it.smartDns }.groupBy { it.providerId }.toSortedMap().map { (id, group) ->
                AppSmartDns(id, group.flatMap { it.domains }.distinct().sorted())
            }
        }
    }

    fun forPackages(packages: List<String>): AppSmartDns =
        if (automaticDomains == true) copy(domains = suggestedDomains(packages)) else this

    fun covers(host: String) = domains.isEmpty() || domains.any { host.equals(it, true) || host.endsWith(".$it", true) }
}

/** The endpoint comes from the enabled registry profiles, not from the card JSON. */
data class AppSmartDnsRuntime(val doh: String, val policy: AppSmartDns) {
    init { require(SmartDnsClient.doh(doh) == doh) { "Некорректный DoH Smart DNS" } }

    companion object {
        fun resolve(context: Context, policies: List<AppSmartDns>): List<AppSmartDnsRuntime> {
            if (policies.isEmpty()) return emptyList()
            val cached = SmartDnsClient.offline(context)
            val missing = policies.firstOrNull { policy -> cached.diagnostics.none { it.id == policy.providerId } }
            val catalog = if (missing != null) SmartDnsClient.loadOrRefresh(context, missing.providerId) else cached
            return policies.map { policy ->
                val link = catalog.providers.firstOrNull { it.id == policy.providerId }?.doh
                    ?: error("Smart DNS ${policy.providerId}: провайдер отключён или отсутствует. Обновите реестр или включите его.")
                AppSmartDnsRuntime(link, policy)
            }
        }
    }
}
