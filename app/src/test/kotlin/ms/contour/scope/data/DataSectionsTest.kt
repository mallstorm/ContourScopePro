package ms.contour.scope.data

import org.junit.Assert.*
import org.junit.Test

class DataSectionsTest {
    @Test fun emptyCategoriesAndViewsNeverAppear() {
        val empty = DataGroup(DataSection.SITES)
        val routing = DataGroup(DataSection.ROUTING, links = listOf(
            DataLink("Серверы", 14, "keys"), DataLink("Источники", 0, "keys")))
        assertEquals(listOf(routing), populatedDataGroups(listOf(empty, routing)))
        assertEquals(listOf(DataView.COLLECTIONS), routing.views)
        assertEquals(listOf("Серверы"), routing.storedLinks.map { it.label })
        assertNull(preferredDataGroup(listOf(empty), null, 0))
    }

    @Test fun selectExistingResultOrReportAndFallbackAfterRemoval() {
        val site = DataGroup(DataSection.SITES, projects = 1, results = 3)
        val reports = DataGroup(DataSection.REPORTS, reports = 2)
        val groups = listOf(site, reports)
        assertEquals(reports, preferredDataGroup(groups, null, 2))
        assertEquals(site, preferredDataGroup(groups, null, 1))
        assertEquals(DataView.RESULTS, preferredDataView(site, null, 1))
        assertEquals(site, preferredDataGroup(listOf(site, reports.copy(reports = 0)), DataSection.REPORTS, 2))
        assertEquals(DataView.PROJECTS, preferredDataView(site.copy(results = 0), DataView.RESULTS, 1))
    }
}
