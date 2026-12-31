package ms.contour.scope

import android.content.Context
import android.net.Uri
import androidx.test.core.app.ApplicationProvider
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.nio.charset.StandardCharsets

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33])
class BackupTransferTest {
    @Test fun preparedPayloadMatchesPreviewAndRestoresWithoutCapturingLaterChanges() {
        val app = ApplicationProvider.getApplicationContext<Context>()
        val prefs = app.getSharedPreferences("speed_test", Context.MODE_PRIVATE)
        assertTrue(prefs.edit().clear().putString("marker", "Тест до подготовки").putString("token", "do-not-export").commit())
        val prepared = BackupManager.prepareExport(app)
        assertTrue(prepared.preview.contains("Карточки маршрутизации") && prepared.preview.contains("ссылки подписок"))
        assertTrue(prepared.preview.contains("Радиоизмерения:"))
        assertTrue(prefs.edit().putString("marker", "Новое значение").commit())

        val file = java.io.File.createTempFile("contour-backup", ".json", app.cacheDir)
        try {
            file.writeBytes(ByteArray(prepared.sizeBytes.toInt() + 16) { 'x'.code.toByte() })
            val uri = Uri.fromFile(file)
            prepared.saveTo(app, uri)
            assertEquals(prepared.sizeBytes, file.length())
            val archive = BackupManager.readBackup(app, uri)
            assertEquals(15, archive.getInt("schemaVersion"))
            assertFalse(archive.toString().contains("do-not-export"))

            BackupManager.restore(app, archive)
            assertEquals("Тест до подготовки", prefs.getString("marker", null))
        } finally {
            file.delete()
        }
    }

    @Test fun importMeasuresBytesAndRejectsBadUtf8AndTrailingPayload() {
        val app = ApplicationProvider.getApplicationContext<Context>()
        val prefs = app.getSharedPreferences("speed_test", Context.MODE_PRIVATE)
        assertTrue(prefs.edit().putString("marker", "Кириллица").commit())
        val stream = ByteArrayOutputStream()
        BackupManager.prepareExport(app).writeTo(stream)
        val bytes = stream.toByteArray()
        assertTrue(String(bytes, StandardCharsets.UTF_8).length < bytes.size)
        assertEquals(15, BackupManager.readBackup(ByteArrayInputStream(bytes), bytes.size.toLong()).getInt("schemaVersion"))
        assertThrows(IOException::class.java) {
            BackupManager.readBackup(ByteArrayInputStream(bytes), bytes.size.toLong() - 1L)
        }
        assertThrows(IOException::class.java) {
            BackupManager.readBackup(ByteArrayInputStream(bytes + byteArrayOf(0xC3.toByte())), Long.MAX_VALUE)
        }
        assertThrows(IllegalArgumentException::class.java) {
            BackupManager.readBackup(ByteArrayInputStream(bytes + " {}".toByteArray()), Long.MAX_VALUE)
        }
        assertThrows(IllegalArgumentException::class.java) {
            BackupManager.readBackup(ByteArrayInputStream(bytes + byteArrayOf(0) + "{}".toByteArray()), Long.MAX_VALUE)
        }
        val hasEscapedNul = String(bytes, StandardCharsets.UTF_8)
            .replace("Кириллица", """Кириллица\u0000""")
        val parsed = BackupManager.readBackup(ByteArrayInputStream(hasEscapedNul.toByteArray()), Long.MAX_VALUE)
        assertEquals("Кириллица\u0000", parsed.getJSONObject("preferences").getJSONObject("speed_test")
            .getJSONObject("marker").getString("value"))
    }

    @Test fun malformedKnownPreferencesCannotAlterExistingData() {
        val app = ApplicationProvider.getApplicationContext<Context>()
        val prefs = app.getSharedPreferences("speed_test", Context.MODE_PRIVATE)
        assertTrue(prefs.edit().putString("marker", "Текущий").commit())
        val broken = BackupManager.createBackup(app)
        broken.getJSONObject("preferences").put("speed_test", "not a preference object")
        assertThrows(IllegalArgumentException::class.java) { BackupManager.restore(app, broken) }

        val encoded = JSONObject().put("type", "int").put("value", 1.5)
        broken.getJSONObject("preferences").put("speed_test", JSONObject().put("marker", encoded))
        assertThrows(IllegalArgumentException::class.java) { BackupManager.restore(app, broken) }
        assertEquals("Текущий", prefs.getString("marker", null))
    }
}
