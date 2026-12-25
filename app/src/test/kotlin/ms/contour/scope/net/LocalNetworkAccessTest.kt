package ms.contour.scope.net

import org.junit.Assert.*
import org.junit.Test

class LocalNetworkAccessTest {
    @Test fun newPermissionIsOnlyRequiredForNewTargetOnNewOs() {
        assertFalse(LocalNetworkAccess.required(36, 37))
        assertFalse(LocalNetworkAccess.required(37, 36))
        assertTrue(LocalNetworkAccess.required(37, 37))
    }
}
