package ms.contour.scope.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import ms.contour.scope.anon.AnonScreen
import ms.contour.scope.design.AppHeader
import ms.contour.scope.design.open
import ms.contour.scope.dpi.DpiScreen
import ms.contour.scope.nav.AppState

/** Здесь остались только DPI и анонимные сети; управление маршрутизацией не встраивается повторно. */
@Composable
fun ProtectScreen(section: Int, state: AppState?, onBack: () -> Unit) {
    var current by rememberSaveable(section) { mutableIntStateOf(section) }
    val context = LocalContext.current
    Column(Modifier.fillMaxSize()) {
        AppHeader(when (current) { 1 -> "DPI"; 2 -> "Onion и I2P"; else -> "Защита и доступ" }, "",
            onBack = if (section < 0 && current > 0) ({ current = -1 }) else onBack)
        when (current) {
            1 -> DpiScreen()
            2 -> AnonScreen()
            else -> Column(Modifier.padding(12.dp)) {
                OutlinedButton(onClick = {
                    if (state != null) state.openRoute("keys")
                    else open(context, ToolActivity::class.java) { putExtra("screen", "keys") }
                }, modifier = Modifier.fillMaxWidth()) { Text("Маршрутизация") }
                OutlinedButton(onClick = {
                    if (state != null) state.openRoute("blocking")
                    else open(context, ToolActivity::class.java) { putExtra("screen", "blocking") }
                }, modifier = Modifier.fillMaxWidth()) { Text("Диагностика блокировок") }
                OutlinedButton(onClick = { current = 1 }, modifier = Modifier.fillMaxWidth()) { Text("DPI") }
                OutlinedButton(onClick = { current = 2 }, modifier = Modifier.fillMaxWidth()) { Text("Onion и I2P") }
            }
        }
    }
}
