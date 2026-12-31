package ms.contour.scope.vpn

import org.junit.Assert.*
import org.junit.Test

class DeviceAppScopeTest {
    @Test fun existingSingleApplicationStaysSelected() {
        val scope = DeviceAppScope.fromStored(setOf("example.old"), false)
        assertEquals(DeviceAppMode.ONLY, scope.mode)
        assertEquals(setOf("example.old") to false, scope.savedSelection())
    }

    @Test fun switchToAllClearsEvenAnOldExclusion() {
        val scope = DeviceAppScope.fromStored(setOf("example.old"), true)
        assertEquals(DeviceAppMode.EXCEPT, scope.mode)
        assertEquals(emptySet<String>() to false, scope.copy(mode = DeviceAppMode.ALL).savedSelection())
    }

    @Test fun emptySelectionNeverSilentlyBecomesAll() {
        assertNull(DeviceAppScope(DeviceAppMode.ONLY, emptySet()).savedSelection())
        assertNull(DeviceAppScope(DeviceAppMode.EXCEPT, emptySet()).savedSelection())
        assertEquals(setOf("example.new") to true, DeviceAppScope(DeviceAppMode.EXCEPT, setOf("example.new")).savedSelection())
    }

    @Test fun dashboardScopeLabelShowsActualSavedChoice() {
        assertEquals("Все",DeviceAppScope.fromStored(emptySet(),false).compactLabel())
        assertEquals("Только: 2",DeviceAppScope.fromStored(setOf("a","b"),false).compactLabel())
        assertEquals("Кроме: 1",DeviceAppScope.fromStored(setOf("a"),true).compactLabel())
    }

}
