package ms.contour.scope.uce

import ms.contour.scope.smartdns.SmartDnsClient

/** A DNS policy for the per-app tunnel; it is not a SOCKS or Xray server. */
data class AppSmartDns(val providerId: String, val domains: List<String> = emptyList()) {
    companion object {
        val chatGpt = listOf("chatgpt.com", "openai.com", "oaistatic.com", "oaiusercontent.com")
        val gemini = listOf("gemini.google.com", "aistudio.google.com", "generativelanguage.googleapis.com")
        val claude = listOf("claude.ai", "anthropic.com")

        fun parse(provider: String, domains: String): AppSmartDns? =
            provider.takeIf { it.matches(Regex("[a-zA-Z0-9._-]{1,72}")) && it != "comss-one" }
                ?.let { AppSmartDns(it, AppRoutes.parseSites(domains).sorted()) }

        fun conflict(routes: List<AppRoute>): String? {
            val active = routes.filter { it.enabled && it.assigned }
            val smart = active.mapNotNull { it.smartDns }.distinct()
            if (smart.isEmpty()) return null
            if (active.any { it.smartDns == null } || smart.size > 1)
                return "Smart DNS: выключите обычные карточки. У включённых карточек Smart DNS должны совпадать провайдер и домены."
            if (active.any { it.decrypt })
                return "Smart DNS: выключите расшифровку HTTPS в карточке."
            return null
        }
    }

    fun covers(host: String) = domains.isEmpty() || domains.any { host.equals(it, true) || host.endsWith(".$it", true) }
}

/** The endpoint comes from the enabled registry profiles, not from the card JSON. */
data class AppSmartDnsRuntime(val doh: String, val policy: AppSmartDns) {
    init { require(SmartDnsClient.doh(doh) == doh) { "Некорректный DoH Smart DNS" } }
}
