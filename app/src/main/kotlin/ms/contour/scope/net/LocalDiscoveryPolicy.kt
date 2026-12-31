package ms.contour.scope.net

import java.net.URI

/** Pure scope and URL policy: no name resolution, no inference from a suffix. */
internal object LocalDiscoveryPolicy {
    fun ipv4(raw: String): Long? {
        val parts = raw.split('.')
        if (parts.size != 4 || parts.any { it.isEmpty() || it.length > 3 || it.any { c -> c !in '0'..'9' } || (it.length > 1 && it[0] == '0') }) return null
        val values = parts.map { it.toIntOrNull() ?: return null }
        if (values.any { it !in 0..255 }) return null
        return values.fold(0L) { ip, n -> (ip shl 8) or n.toLong() }
    }
    fun literal(ip: Long): String = (24 downTo 0 step 8).joinToString(".") { ((ip ushr it) and 255).toString() }
    fun privateV4(ip: Long): Boolean = ip in 0x0a000000L..0x0affffffL || ip in 0xac100000L..0xac1fffffL || ip in 0xc0a80000L..0xc0a8ffffL
    private fun mask(prefix: Int) = if (prefix == 0) 0L else (0xffffffffL shl (32 - prefix)) and 0xffffffffL
    /** API-28-compatible numeric prefix match; never resolves names. */
    fun samePrefix(first: ByteArray, second: ByteArray, prefix: Int): Boolean {
        if (first.size != second.size || first.size !in setOf(4,16) || prefix !in 1..(first.size * 8)) return false
        val whole = prefix / 8
        for (i in 0 until whole) if (first[i] != second[i]) return false
        val tail = prefix % 8
        if (tail == 0) return true
        val mask = (0xff shl (8 - tail)) and 0xff
        return (first[whole].toInt() and mask) == (second[whole].toInt() and mask)
    }
    fun sameV4(local: String, prefix: Int, peer: String): Boolean {
        val self = ipv4(local) ?: return false; val other = ipv4(peer) ?: return false
        if (prefix !in 1..32 || !privateV4(self) || !privateV4(other) || (self and mask(prefix)) != (other and mask(prefix))) return false
        return prefix >= 31 || (other != (self and mask(prefix)) && other != ((self and mask(prefix)) or (0xffffffffL xor mask(prefix))))
    }
    fun gatewayV4(local: String, prefix: Int, gateway: String): Boolean {
        val self = ipv4(local) ?: return false
        val peer = ipv4(gateway) ?: return false
        if (prefix !in 1..31 || !privateV4(self) || !privateV4(peer) || self == peer || (self and mask(prefix)) != (peer and mask(prefix))) return false
        return prefix == 31 || (peer != (self and mask(prefix)) && peer != ((self and mask(prefix)) or (0xffffffffL xor mask(prefix))))
    }
    fun presenceEligible(local: String, prefix: Int, gateway: String?, peer: String): Boolean =
        prefix in 16..30 && peer != local && peer != gateway && sameV4(local, maxOf(24,prefix), peer)
    fun presenceTargets(local: String, prefix: Int, gateway: String?, known: Set<String>): List<String> {
        val ip = ipv4(local) ?: return emptyList()
        if (!privateV4(ip) || prefix !in 16..30) return emptyList()
        val boundedPrefix=maxOf(prefix,24)
        val start = ip and mask(boundedPrefix)
        val end = start or (0xffffffffL xor mask(boundedPrefix))
        return (start + 1 until end).map(::literal).filter { it != local && it != gateway && it !in known }
    }
    /** Only exact local numeric IPv4, strict safe URL path, no credential/query/fragment/dot traversal. */
    fun endpoint(raw: String, gateway: String): URI? {
        if (raw.length !in 1..768 || ipv4(gateway)?.let(::privateV4) != true || raw.any { it.code !in 33..126 }) return null
        val uri = runCatching { URI(raw) }.getOrNull() ?: return null
        val scheme = uri.scheme?.lowercase()
        if (scheme !in setOf("http", "https") || uri.host != gateway || uri.rawUserInfo != null || uri.rawQuery != null || uri.rawFragment != null || uri.port !in -1..65535 || uri.port == 0) return null
        if (uri.rawAuthority != gateway && uri.rawAuthority != "$gateway:${uri.port}") return null
        val path = uri.rawPath.orEmpty().ifEmpty { "/" }
        if (path.length > 512 || !path.startsWith("/") || path.startsWith("//") || path.split('/').any { it == "." || it == ".." } ||
            path.any { !(it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it in "/._-~") }) return null
        return URI(scheme, null, gateway, uri.port, path, null, null)
    }
    fun presentation(raw: String, description: URI, gateway: String): URI? {
        if (raw.isEmpty() || raw.length > 512 || raw.startsWith("//") || raw.any { it.code !in 33..126 } ||
            raw.split('/').any { it == "." || it == ".." }) return null
        val relative = runCatching { URI(raw) }.getOrNull() ?: return null
        return endpoint(description.resolve(relative).toString(), gateway)
    }
    fun webRedirect(current: URI, status: Int, location: String?, gateway: String): URI? {
        if (status !in setOf(301,302,303,307,308) || location.isNullOrBlank()) return null
        val next = presentation(location, current, gateway) ?: return null
        if (next == current || (current.scheme == "https" && next.scheme != "https")) return null
        return next
    }
    fun eligibleWebStatus(code: Int) = code in 200..299 || code == 401 || code == 403
    fun igd(value: String) = Regex("^urn:schemas-upnp-org:device:InternetGatewayDevice:[1-9][0-9]?$", RegexOption.IGNORE_CASE).matches(value.trim())
    /** Actual network callback can revoke the exact owner even before UI handles it. */
    class Owner(private val current: () -> Boolean) {
        private val revoked = java.util.concurrent.atomic.AtomicBoolean(false)
        private val sockets = java.util.concurrent.ConcurrentHashMap.newKeySet<java.io.Closeable>()
        /** Cheap latch only: no ConnectivityManager work in byte-at-a-time parsing. */
        fun alive(): Boolean = !revoked.get()
        fun valid(): Boolean {
            if (!alive()) return false
            if (!runCatching(current).getOrDefault(false)) cancel()
            return !revoked.get()
        }
        fun track(socket: java.io.Closeable): Boolean {
            sockets.add(socket)
            if (!valid()) { forget(socket); runCatching { socket.close() }; return false }
            return true
        }
        fun forget(socket: java.io.Closeable) { sockets.remove(socket) }
        fun cancel() {
            revoked.set(true)
            sockets.forEach { runCatching { it.close() } }
            sockets.clear()
        }
    }
}
