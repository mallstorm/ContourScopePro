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
import ms.contour.scope.data.DATA_TABS
import ms.contour.scope.data.DataBody

/** Вкладка «Данные»: три раздела без повторов — проекты (объекты), история запусков и отчёты. Каждый показывает только своё. */
@Composable
fun DataHub(state: AppState, startTab: Int = 0) {
    var tab by remember { mutableIntStateOf(startTab.coerceIn(0, 2)) }
    Column(Modifier.fillMaxSize()) {
        AppHeader("Данные", "Проекты, история и отчёты", logo = true,
            actions = { HeaderMenu(listOf("Сессии радиоизмерений" to { state.openRoute("radio", 1) }, "Настройки и резервная копия" to { state.openRoute("settings") })) }
        )
        ConsoleLabel("ХРАНИЛИЩЕ", Modifier.padding(start = 12.dp, top = 10.dp))
        SegmentedTabs(DATA_TABS, tab, { tab = it }, icons = listOf(Icons.Rounded.FolderOpen, Icons.Rounded.History, Icons.Rounded.Description), modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp))
        Box(Modifier.weight(1f).fillMaxWidth()) { DataBody(tab) }
    }
}
