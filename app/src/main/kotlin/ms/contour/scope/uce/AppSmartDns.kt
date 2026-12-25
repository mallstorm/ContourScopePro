package ms.contour.scope.uce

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
            if (smart.map { it.providerId }.distinct().size > 1)
                return "Для включённых карточек Smart DNS выберите один и тот же провайдер."
            if (smart.any { it.domains.isEmpty() } &&
                (active.any { it.smartDns == null } || smart.any { it.domains.isNotEmpty() }))
                return "Для совмещения с другими маршрутами укажите домены в каждой карточке Smart DNS."
            if (active.any { it.smartDns != null && it.decrypt })
                return "Smart DNS: выключите расшифровку HTTPS в карточке Smart DNS."
            return null
        }

        /** The Android system DNS resolver does not label individual queries with a card id. */
        fun activePolicy(routes: List<AppRoute>): AppSmartDns? {
            require(conflict(routes) == null)
            val policies = enabled(routes).mapNotNull { it.smartDns }
            val first = policies.firstOrNull() ?: return null
            return first.copy(domains = policies.flatMap { it.domains }.distinct().sorted())
        }
    }

    fun forPackages(packages: List<String>): AppSmartDns =
        if (automaticDomains == true) copy(domains = suggestedDomains(packages)) else this

    fun covers(host: String) = domains.isEmpty() || domains.any { host.equals(it, true) || host.endsWith(".$it", true) }
}

/** The endpoint comes from the enabled registry profiles, not from the card JSON. */
data class AppSmartDnsRuntime(val doh: String, val policy: AppSmartDns) {
    init { require(SmartDnsClient.doh(doh) == doh) { "Некорректный DoH Smart DNS" } }
}
