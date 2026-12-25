package ms.contour.scope.uce

internal object SourceImportCache {
    fun key(source: Source, protocols: Set<Protocol>, limit: Int = Scanner.DEFAULT_SOURCE_LIMIT): String =
        "v1|${java.security.MessageDigest.getInstance("SHA-256").digest(source.url.toByteArray()).joinToString("") { "%02x".format(it.toInt() and 255) }}|${source.defaultProtocol?.wire.orEmpty()}|${protocols.map { it.wire }.sorted().joinToString(",")}|$limit"

    fun usable(source: Source, key: String): Boolean =
        source.importKey == key && source.received > 0 && (source.etag.isNotEmpty() || source.lastModified.isNotEmpty())
}

/** Highest-value sources start first, but never exclude an enabled, due source. */
internal object SourcePriority {
    fun order(sources: List<Source>, exclusiveWorking: Map<String, Int>): List<Source> =
        sources.sortedWith(compareByDescending<Source> { it.errors == 0 }
            .thenByDescending { exclusiveWorking[it.id] ?: 0 }
            .thenByDescending { it.checked == 0 }
            .thenByDescending { it.yield }
            .thenByDescending { it.working }
            .thenBy { it.fetchedAt }
            .thenBy { it.id })
}
