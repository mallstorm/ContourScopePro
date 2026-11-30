package pro.sitescope.app.keys

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class KeyQualityPolicyTest {
    @Test fun speedDoesNotDecideReachability() {
        assertTrue(KeyQualityPolicy.reachable(50))
        assertTrue(KeyQualityPolicy.reachable(2000))
        assertFalse(KeyQualityPolicy.reachable(-2))
    }

    @Test fun latencyCategoriesMatchSpecification() {
        assertEquals("Отличный", KeyQualityPolicy.className(200))
        assertEquals("Быстрый", KeyQualityPolicy.className(500))
        assertEquals("Нормальный", KeyQualityPolicy.className(1000))
        assertEquals("Медленный", KeyQualityPolicy.className(2500))
        assertEquals("Очень медленный", KeyQualityPolicy.className(2501))
    }

    @Test fun workingStatusRequiresRealRoutedProof() {
        val key = KeyItem("vless://id@vpn.example:443", "test", "vless", "vpn.example", 443, "test", 0)
        key.ms = 80
        assertFalse(key.alive)
        key.validation = XrayKeyValidator.VERIFIED
        key.validationAt = System.currentTimeMillis()
        key.validationMs = 999
        assertTrue(key.alive)
        key.validationMs = 2000
        assertTrue(key.alive)
        assertTrue(key.slowButAlive)
    }

    @Test fun duplicateFingerprintNormalizesLabelsAndQueryOrder() {
        val first = "vless://id@vpn.example:443?type=grpc&security=tls#first"
        val second = "vless://id@VPN.EXAMPLE:443?security=tls&type=grpc#second"
        assertEquals(KeyBlocklistStore.fingerprint(first), KeyBlocklistStore.fingerprint(second))
    }
}
