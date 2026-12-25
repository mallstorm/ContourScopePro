package ms.contour.scope

import org.junit.Assert.*
import org.junit.Test

class MdnsIpv6AddressTest {
    @Test fun linkLocalAddressKeepsInterfaceAndFamily() {
        val parsed = MdnsPacketParser.Result()
        parsed.addressesByHost["printer.local"] = arrayListOf("192.168.1.20", "fe80::1234")
        assertEquals("192.168.1.20", NetworkDiscoveryEngine.mdnsAddress(parsed, "printer.local.", "192.168.1.2", false, "wlan0"))
        assertEquals("fe80::1234%wlan0", NetworkDiscoveryEngine.mdnsAddress(parsed, "printer.local.", "fe80::1%wlan0", true, "wlan0"))
    }
}
