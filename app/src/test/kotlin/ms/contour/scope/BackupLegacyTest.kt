package ms.contour.scope

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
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
}
