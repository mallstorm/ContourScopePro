package ms.contour.scope

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.imePadding
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.delay
import ms.contour.scope.design.AppTheme

/** Редактор hosts: профили записей, применение через root или локальный DNS-VPN, комбинированный режим с Xray. */
class HostsActivity : ComponentActivity() {
    private var pendingExport = ""
    private lateinit var model: HostsModel

    private val consent = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { model.onConsentResult(it.resultCode == RESULT_OK) }
    private val import = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> if (uri != null) model.onImportPicked(uri) }
    private val export = registerForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri -> if (uri != null) model.onExportPicked(uri, pendingExport) }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        model = HostsModel(this, { consent.launch(it) }, { import.launch(arrayOf("text/*")) }, { text -> pendingExport = text; export.launch(model.exportName(text)) })
        setContent {
            AppTheme {
                val owner = LocalLifecycleOwner.current
                // Состояние службы читается раз в секунду, пока экран на виду.
                LaunchedEffect(owner) { owner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) { model.reloadAll(); while (true) { delay(1000); model.poll() } } }
                Column(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).imePadding()) { HostsScreen(model) { finish() } }
            }
        }
    }
}
