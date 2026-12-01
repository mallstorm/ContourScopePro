package ms.contour.scope.ui

import ms.contour.scope.nav.AppState
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.BigField
import ms.contour.scope.design.ConfirmDialog
import ms.contour.scope.design.EmptyState
import ms.contour.scope.design.HeaderMenu
import ms.contour.scope.design.IconBadge
import ms.contour.scope.design.MiniChip
import ms.contour.scope.design.Pill
import ms.contour.scope.design.SegmentedTabs
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.TextDialog
import ms.contour.scope.design.open
import ms.contour.scope.design.scoreColor
import ms.contour.scope.design.shareText
import ms.contour.scope.design.toast
import ms.contour.scope.design.tones
import android.app.Activity
import android.content.Context
import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import ms.contour.scope.DataStore
import ms.contour.scope.Models
import ms.contour.scope.ProtocolRouter
import ms.contour.scope.net.PortRow
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import ms.contour.scope.data.DataOverview
import ms.contour.scope.data.SavedReports
import ms.contour.scope.data.ReportsScreen
import ms.contour.scope.data.ProjectsTab
import ms.contour.scope.data.HistoryTab

/** Вкладка «Данные» в оболочке: тёмная шапка, сегменты «Проекты / История / Отчёты» и содержимое с прокруткой внутри списка. */
@Composable
fun DataHub(state: AppState, startTab: Int = 0) {
    var tab by remember { mutableIntStateOf(startTab.coerceIn(0, 2)) }
    var fullProjects by remember { mutableStateOf(false) }
    var reportMode by remember { mutableIntStateOf(0) }
    Column(Modifier.fillMaxSize()) {
        AppHeader("Данные", "Проекты, история и отчёты", logo = true,
            actions = { HeaderMenu(listOf("Сессии радиоизмерений" to { state.openRoute("radio", 1) }, "Настройки и резервная копия" to { state.openRoute("settings") })) }
        ) { StatusPills(state) }
        SegmentedTabs(listOf("Проекты", "История", "Отчёты"), tab, { tab = it; fullProjects = false }, icons = listOf(Icons.Rounded.FolderOpen, Icons.Rounded.History, Icons.Rounded.Description), modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp))
        Box(Modifier.weight(1f).fillMaxWidth()) {
            when (tab) {
                0 -> if (fullProjects) { BackHandler { fullProjects = false }; ProjectsTab() } else DataOverview(onTab = { if (it == 3) { tab = 2; reportMode = 1 } else { tab = it; if (it == 2) reportMode = 0 } }, onAllProjects = { fullProjects = true })
                1 -> HistoryTab()
                else -> Column(Modifier.fillMaxSize()) {
                    Row(Modifier.padding(horizontal = 12.dp, vertical = 2.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        MiniChip("Сохранённые", reportMode == 0) { reportMode = 0 }
                        MiniChip("Новый отчёт", reportMode == 1) { reportMode = 1 }
                    }
                    Box(Modifier.weight(1f).fillMaxWidth()) { if (reportMode == 0) SavedReports(onNew = { reportMode = 1 }) else ReportsScreen() }
                }
            }
        }
    }
}
