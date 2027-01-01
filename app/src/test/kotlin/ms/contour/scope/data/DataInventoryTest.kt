package ms.contour.scope.data

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import ms.contour.scope.DataStore
import ms.contour.scope.Models
import ms.contour.scope.core.ReportLog
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class DataInventoryTest {
    @Test fun persistedAuditAndReportCreateCategoriesAndRemovingThemHidesCategories() {
        val context = ApplicationProvider.getApplicationContext<Application>()
        val store = DataStore(context)
        val before = loadDataGroups(context)
        assertFalse(before.any { it.section == DataSection.SITES || it.section == DataSection.REPORTS })
        val audit = Models.AuditResult().apply {
            target = "https://example.test"
            host = "example.test"
            timestamp = 100
            score = 75
        }
        store.saveAudit(audit)
        ReportLog.add(context, "test.pdf", "Тест", "PDF", 128)
        val after = loadDataGroups(context)
        val sites = after.single { it.section == DataSection.SITES }
        assertEquals(1, sites.projects)
        assertEquals(1, sites.results)
        assertEquals(1, after.single { it.section == DataSection.REPORTS }.reports)
        store.clearHistory()
        store.removeProject("SEO", audit.target)
        ReportLog.clear(context)
        assertFalse(loadDataGroups(context).any { it.section == DataSection.SITES || it.section == DataSection.REPORTS })
    }
}
