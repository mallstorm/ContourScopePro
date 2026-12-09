package ms.contour.scope

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import android.content.Context
import androidx.test.core.app.ApplicationProvider
import ms.contour.scope.uce.NetworkRoute
import ms.contour.scope.uce.RouteContext
import ms.contour.scope.uce.RoutedArea
import ms.contour.scope.uce.ToolRoutes
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Копия, сделанная до переименования, остаётся способом перенести данные. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33])
class BackupLegacyTest {
    @Test fun oldBackupIsRenamedOnImport() {
        val old = "site" + "scope"
        val root = JSONObject().put("format", "Site" + "ScopeProBackup").put("preferences", JSONObject()
            .put("${old}_data_v1", JSONObject().put("a", 1)).put("${old}_iptv", JSONObject()).put("speed_test", JSONObject()))
        val out = BackupManager.upgradeLegacy(root)
        assertEquals("ContourScopeProBackup", out.getString("format"))
        val prefs = out.getJSONObject("preferences")
        assertEquals(1, prefs.getJSONObject("contour_data_v1").getInt("a"))
        assertTrue(prefs.has("contour_iptv") && prefs.has("speed_test"))
        assertFalse(prefs.has("${old}_data_v1"))
    }

    @Test fun currentBackupIsLeftAlone() {
        val root = JSONObject().put("format", "ContourScopeProBackup").put("preferences", JSONObject().put("speed_test", JSONObject()))
        assertEquals(root.toString(), BackupManager.upgradeLegacy(root).toString())
    }

    @Test fun portableRoutesRoundTripAndInvalidRoutesCannotOverwriteLiveChoices() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        val prefs = context.getSharedPreferences(ToolRoutes.PREFS, Context.MODE_PRIVATE)
        prefs.edit().clear().putString("SITE", "UCE_PROXY")
            .putString("unknown", "secret-not-a-route").putString("TV", "not-a-route").commit()
        ToolRoutes.init(context) { RouteContext() }

        val backup = BackupManager.createBackup(context)
        val routes = backup.getJSONObject("preferences").getJSONObject(ToolRoutes.PREFS)
        assertEquals(1, routes.length())
        assertEquals("UCE_PROXY", routes.getJSONObject("SITE").getString("value"))
        assertFalse(backup.toString().contains("secret-not-a-route"))

        ToolRoutes.select(RoutedArea.SITE, NetworkRoute.TOR)
        val malformed = JSONObject(backup.toString())
        malformed.getJSONObject("preferences").getJSONObject(ToolRoutes.PREFS)
            .put("SITE", JSONObject().put("type", "string").put("value", "not-a-route"))
        assertThrows(IllegalArgumentException::class.java) { BackupManager.restore(context, malformed) }
        assertEquals(NetworkRoute.TOR, ToolRoutes.route(RoutedArea.SITE))

        BackupManager.restore(context, backup)
        assertEquals("UCE_PROXY", prefs.getString("SITE", null))
        assertEquals(NetworkRoute.UCE_PROXY, ToolRoutes.route(RoutedArea.SITE))
        assertTrue(BackupManager.describe(backup).contains("Маршруты инструментов: 1"))
    }
}
