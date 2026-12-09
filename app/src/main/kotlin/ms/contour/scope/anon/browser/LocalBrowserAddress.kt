package ms.contour.scope.anon.browser

import java.net.IDN
import java.net.URI
import java.net.URLEncoder
import java.util.Locale

internal data class BrowserAddress(val url: String, val host: String) {
    val modeHint: String? get() = when {
        host.endsWith(".onion") -> "tor"
        host.endsWith(".i2p") -> "i2p"
        else -> null
    }

    /**
     * Only HTTP(S) addresses may cross between tabs or profiles. Never send a malformed
     * hostname, an unsupported URI or an anonymous-network address to a search engine.
     */
    companion object {
        private val explicit = Regex("^[a-zA-Z][a-zA-Z0-9+.-]*:")
        fun parse(input: String, search: Boolean = false): BrowserAddress? {
            val value = input.trim()
            if (value.isEmpty() || value.length > 4096 ||
                value.any { it.isISOControl() || it == '\\' }) return null
            val lower = value.lowercase(Locale.ROOT)
            if (search && !explicit.containsMatchIn(value) &&
                !value.any { it in ".@/:?#%" }) {
                return parse("https://www.google.com/search?q=" + URLEncoder.encode(value, "UTF-8"))
            }
            if (value.any(Char::isWhitespace)) return null
            val withScheme = when {
                lower.startsWith("http://") || lower.startsWith("https://") -> value
                // An address without a scheme can include an explicit numeric port.
                explicit.containsMatchIn(value) && !Regex("^[a-zA-Z0-9.-]+:[0-9]+([/?#].*)?$").matches(value) -> return null
                value.startsWith("//") -> return null
                else -> {
                    val authority = lower.substringBefore('/').substringBefore('?').substringBefore('#').substringBefore(':').trimEnd('.')
                    val scheme = if (authority.endsWith(".onion") || authority.endsWith(".i2p")) "http" else "https"
                    "$scheme://$value"
                }
            }
            val uri = runCatching { URI(withScheme) }.getOrNull() ?: return null
            val authority = uri.rawAuthority ?: return null
            if (authority.isEmpty() || authority.any { it == '@' || it == '%' || it == '[' || it == ']' }) return null
            val name = authority.substringBefore(':')
            val canonical = runCatching { IDN.toASCII(name, IDN.USE_STD3_ASCII_RULES) }.getOrNull()?.let { LocalBrowserMode.canonicalHost(it) }
                ?: return null
            val portString = if (':' in authority) authority.substringAfter(':') else null
            val port = portString?.let { it.toIntOrNull()?.takeIf { p -> p in 1..65535 } ?: return null }
            val scheme = uri.scheme.lowercase(Locale.ROOT)
            if (scheme != "http" && scheme != "https") return null
            if (port != null && port != if (scheme == "https") 443 else 80) return null
            val rest = (uri.rawPath.orEmpty().ifEmpty { "/" }) +
                (uri.rawQuery?.let { "?$it" } ?: "") + (uri.rawFragment?.let { "#$it" } ?: "")
            return BrowserAddress(URI("$scheme://$canonical${port?.let { ":$it" }.orEmpty()}$rest").toASCIIString(), canonical)
        }
    }
}
