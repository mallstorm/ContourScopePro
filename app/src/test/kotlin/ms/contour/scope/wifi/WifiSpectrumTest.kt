package ms.contour.scope.wifi

import org.junit.Assert.*
import org.junit.Test

class WifiSpectrumTest {
    private fun ap(id: String, f: Int, width: String, center: Int = 0, center2: Int = 0, band: String = "5 ГГц") =
        WifiNetwork(id, id, -60, f, 1, band, "WPA2", false, false, width, 0, center, center2)
    @Test fun widthAndCentersMatter() {
        val wide = ap("a", 5180, "80", 5210)
        assertTrue(WifiSpectrum.overlaps(wide, ap("b", 5240, "20")))
        assertFalse(WifiSpectrum.overlaps(wide, ap("c", 5260, "20")))
        assertFalse(WifiSpectrum.overlaps(wide, ap("a", 5180, "20")))
        assertFalse(WifiSpectrum.overlaps(wide, ap("d", 5210, "20", band = "6 ГГц")))
    }
    @Test fun twoNonContiguousSegmentsDoNotCoverTheGap() {
        val split = ap("a", 5180, "80+80", 5210, 5775)
        assertTrue(WifiSpectrum.overlaps(split, ap("b", 5785, "20")))
        assertFalse(WifiSpectrum.overlaps(split, ap("c", 5500, "20")))
    }
    @Test fun legacyBandUsesFrequencyNotChannelIndex() {
        val a = ap("a", 2412, "20", band = "2.4 ГГц")
        assertTrue(WifiSpectrum.overlaps(a, ap("b", 2427, "20", band = "2.4 ГГц")))
        assertFalse(WifiSpectrum.overlaps(a, ap("c", 2437, "20", band = "2.4 ГГц")))
    }
}
