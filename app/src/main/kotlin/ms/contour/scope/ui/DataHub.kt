package ms.contour.scope.ui

import androidx.compose.foundation.layout.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import ms.contour.scope.data.DataScreen
import ms.contour.scope.design.AppHeader
import ms.contour.scope.nav.AppState

/** The data library shows only populated module categories. Live jobs belong in Tasks. */
@Composable
fun DataHub(state: AppState, startTab: Int = 0) {
    Column(Modifier.fillMaxSize()) {
        AppHeader("Данные", "Сохранённое по разделам", logo = true)
        Box(Modifier.weight(1f).fillMaxWidth()) {
            DataScreen(startTab) { name, tab -> state.openRoute(name, tab) }
        }
    }
}
