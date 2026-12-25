package ms.contour.scope.wifi

internal object WifiSpectrum {
    private fun intervals(n: WifiNetwork): List<Pair<Int, Int>> {
        val width = if (n.width == "80+80") 80 else n.width.toIntOrNull()?.takeIf { it in listOf(20, 40, 80, 160, 320) } ?: 20
        val center = n.center0.takeIf { width > 20 && it > 0 && kotlin.math.abs(it - n.frequency) <= width / 2 } ?: n.frequency
        val first = (center - width / 2) to (center + width / 2)
        return if (n.width == "80+80" && n.center1 > 0 && kotlin.math.abs(n.center1 - center) >= 80)
            listOf(first, (n.center1 - 40) to (n.center1 + 40)) else listOf(first)
    }
    fun overlaps(a: WifiNetwork, b: WifiNetwork): Boolean {
        if (a === b || a.bssid.isNotBlank() && a.bssid == b.bssid || a.band != b.band || a.band == "?" ||
            a.frequency <= 0 || b.frequency <= 0) return false
        return intervals(a).any { x -> intervals(b).any { y -> maxOf(x.first, y.first) < minOf(x.second, y.second) } }
    }
}
