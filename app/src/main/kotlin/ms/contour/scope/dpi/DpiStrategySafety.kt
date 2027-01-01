package ms.contour.scope.dpi

/** Reject only position conflicts that are provable from one ByeDPI group.
 * Complex offsets are left for the isolated control probe, not guessed at. */
object DpiStrategySafety {
    private val position = Regex("^(-?[0-9]+)(?:\\+([shn])([em])?)?$")
    private val longParts = setOf("split", "disorder", "oob", "disoob", "fake")
    private val legacyFake = Regex("""^-f-1\s+-t\d+\s+-n\s+\S+\s+-Qr\s+-s1\+s$""")
    private val splitCancel = Regex("""split cancel: pos=(\d+)-(\d+), n=\d+""")

    fun backwardsLog(line: String): Boolean {
        val m = splitCancel.find(line) ?: return false
        val first = m.groupValues[1].toLongOrNull() ?: return false
        val next = m.groupValues[2].toLongOrNull() ?: return false
        return next < first
    }

    fun reason(line: String): String? {
        val normalized = DpiArgs.split(line).joinToString(" ")
        // This exact bundled family was observed on Redmi: n-1 then SNI+1.
        if (legacyFake.matches(normalized)) return "Старая комбинация fake/split: обратный порядок разрезов"
        val tokens = DpiArgs.split(line)
        val last = mutableMapOf<String, Long>()
        var i = 0
        while (i < tokens.size) {
            val token = tokens[i++]
            if (token.startsWith("-A") && !token.startsWith("--") || token == "--auto" || token.startsWith("--auto=")) {
                last.clear()
                if (token == "-A" || token == "--auto") i++
                continue
            }
            val value = when {
                token.startsWith("--") && token.substringBefore('=').drop(2) in longParts ->
                    if ('=' in token) token.substringAfter('=') else tokens.getOrNull(i++)
                token.length >= 2 && token[0] == '-' && token[1] in "sdoqf" ->
                    if (token.length > 2) token.drop(2) else tokens.getOrNull(i++)
                else -> null
            } ?: continue
            val m = position.matchEntire(value) ?: continue
            val p = m.groupValues[1].toLongOrNull() ?: continue
            val base = m.groupValues[2]
            val flag = m.groupValues[3]
            // +n with no suffix follows normal absolute/end-relative offsets.
            val anchor = when {
                base == "s" || base == "h" -> base + flag
                flag == "m" -> "middle"
                flag == "e" || p < 0 -> "end"
                else -> "start"
            }
            val previous = last[anchor]
            if (previous != null && p < previous)
                return "Обратный порядок разрезов: $previous → $p ($value)"
            last[anchor] = p
        }
        return null
    }

    fun usable(lines: List<String>): List<String> = lines.distinct().filter { reason(it) == null }
}
