package ms.contour.scope.data

import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.file.Files

class LocalStorageTest {
    @get:Rule val temp = TemporaryFolder()
    private val now = 1_800_000_000_000L
    private fun file(root: File, name: String, daysOld: Int): File =
        File(root, name).also { it.writeText("sample"); check(it.setLastModified(now - daysOld * 86_400_000L)) }

    @Test fun onlyOldRegularFinalizedRecordingsCanBeSelected() {
        val root = temp.newFolder("recordings")
        val old = file(root, "old.ts", 2)
        file(root, "now.ts", 0)
        file(root, "active.recording", 2)
        file(root, ".private.ts", 2)
        Files.createSymbolicLink(File(root, "alias.ts").toPath(), old.toPath())
        assertEquals(old.length(), LocalStorage.snapshotRecording(root, old.name, now)?.bytes)
        for (name in listOf("now.ts", "active.recording", ".private.ts", "alias.ts", "../old.ts", "..\\old.ts"))
            assertNull(name, LocalStorage.snapshotRecording(root, name, now))
    }

    @Test fun onlySelectedUnchangedUnprotectedFilesAreDeleted() {
        val root = temp.newFolder("recordings")
        val old = file(root, "old.ts", 2)
        val changed = file(root, "changed.ts", 2)
        val protected = file(root, "protected.ts", 2)
        val unselected = file(root, "unselected.ts", 2)
        val outside = file(temp.newFolder("outside"), "outside.ts", 2)
        val selected = listOf(old, changed, protected, outside).map { LocalStorage.snapshotRecording(it.parentFile!!, it.name, now)!! }
        changed.appendText("modified")
        val result = LocalStorage.removeChecked(listOf(root), selected, now) { it == protected }
        assertEquals(LocalStorage.Removal(deleted = 1, skipped = 3), result)
        assertFalse(old.exists())
        for (file in listOf(changed, protected, unselected, outside)) assertTrue(file.exists())
    }
}
