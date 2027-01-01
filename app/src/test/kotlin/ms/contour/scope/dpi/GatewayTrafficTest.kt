package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class GatewayTrafficTest {
    @Test fun parserRejectsInvalidOrNegativeReports() {
        assertEquals(GatewaySample(27, 42, 100), GatewaySample.parse("CONTOUR_TRAFFIC_V1 27 42", 100))
        for (invalid in listOf("unrelated 1 2", "CONTOUR_TRAFFIC_V1 -1 1", "CONTOUR_TRAFFIC_V1 1 2 extra", "CONTOUR_TRAFFIC_V1 999999999999999999999 0"))
            assertNull(GatewaySample.parse(invalid, 100))
    }
    @Test fun ratesReflectTransferThenIdleAndResetOnNewProcess() {
        val meter = GatewayMeter()
        assertEquals(GatewayTraffic(0, 0, 0, 0), meter.update(1, GatewaySample(0, 0, 1000), 1000))
        val active = meter.update(1, GatewaySample(30, 100, 2000), 2000)!!
        assertTrue(active.active)
        assertEquals(GatewayTraffic(30, 100, 30, 100), active)
        assertEquals(GatewayTraffic(30, 100, 0, 0), meter.update(1, GatewaySample(30, 100, 3000), 3000))
        assertNull(meter.update(1, GatewaySample(30, 100, 3000), 7000))
        assertEquals(GatewayTraffic(5, 6, 0, 0), meter.update(2, GatewaySample(5, 6, 7100), 7100))
    }
}
