package ms.contour.scope.anon.browser

import java.net.URI
import java.util.Locale

/** Dedicated operator-controlled origin; paths, tokens and credentials are not configuration. */
@ConsistentCopyVisibility
internal data class CloudConsoleOrigin private constructor(val host: String, val port: Int) {
    val url: String get() = "https://$host" + (if (port == 443) "" else ":$port") + "/"

    fun permits(raw: String): Boolean {
        val uri = parseUri(raw) ?: return false
        return tryOrigin(uri) == this
    }

    fun matchesAuthHost(raw: String): Boolean =
        raw.equals(host, ignoreCase = true) ||
            raw.equals("$host:$port", ignoreCase = true)

    companion object {
        fun parse(input: String): CloudConsoleOrigin? {
            val uri = parseUri(input.trim()) ?: return null
            if (uri.rawPath !in setOf("", "/") || uri.rawQuery != null || uri.rawFragment != null) return null
            return tryOrigin(uri)
        }

        private fun parseUri(raw: String): URI? {
            if (raw.length !in 1..8192 || raw.any { it.isWhitespace() || it == '\\' || it.code < 32 }) return null
            return runCatching { URI(raw) }.getOrNull()
        }

        private fun tryOrigin(uri: URI): CloudConsoleOrigin? {
            if (uri.isOpaque || !uri.scheme.equals("https", ignoreCase = true) || uri.rawUserInfo != null) return null
            val host = uri.host?.lowercase(Locale.ROOT) ?: return null
            val port = if (uri.port == -1) 443 else uri.port
            if (port !in 1..65535 || host.endsWith('.') || uri.rawAuthority.endsWith(':')) return null
            // Explicitly reject alternate encodings/port ambiguity instead of normalizing a different host.
            if (!uri.rawAuthority.equals(host, ignoreCase = true) &&
                !uri.rawAuthority.equals("$host:$port", ignoreCase = true)) return null
            return CloudConsoleOrigin(host, port)
        }
    }
}

internal data class CloudConsoleEndpoints(val tor: CloudConsoleOrigin? = null, val i2p: CloudConsoleOrigin? = null) {
    fun distinct(): Boolean = tor == null || i2p == null || tor != i2p
}
