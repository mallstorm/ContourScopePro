package ms.contour.scope.vpn.session

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** VPN-сервисы запускаются и останавливаются только менеджером (и ими самими). */
class VpnEntryPointsTest {
    private val allowed = setOf("VpnSessionManager.kt", "VpnContract.kt", "HostsVpnService.java", "AppRouteService.kt", "DpiVpnService.kt")
    private val forbidden = listOf(
        Regex("""HostsVpnService(\.class|::class)"""), Regex("""DpiVpnService(\.class|::class)"""),
        Regex("""AppRouteService(\.class|::class)"""), Regex("""AppRouteService\.(start|stop)\("""),
        Regex("""VpnService\.prepare\("""),
        Regex("""VpnContract\.(HOSTS|APP_ROUTES|DPI_VPN|DPI_PROXY)_SERVICE""")
    )

    @Test fun noStartOrStopOutsideManager() {
        val root = File("src/main")
        assertTrue(root.isDirectory)
        val found = root.walkTopDown().filter { it.extension == "kt" || it.extension == "java" }
            .filter { it.name !in allowed }
            .flatMap { file -> file.readLines().mapIndexedNotNull { i, line ->
                if (forbidden.any { it.containsMatchIn(line) }) "${file.name}:${i + 1}" else null }.asSequence() }
            .toList()
        assertEquals(emptyList<String>(), found)
    }
}
