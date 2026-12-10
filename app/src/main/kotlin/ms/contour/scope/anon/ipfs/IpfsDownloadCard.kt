package ms.contour.scope.anon.ipfs

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.withContext
import ms.contour.scope.design.SoftCard
import ms.contour.scope.uce.RoutedArea
import ms.contour.scope.uce.ToolRoutes

@Composable
internal fun IpfsDownloadCard() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var expanded by rememberSaveable { mutableStateOf(false) }
    var address by rememberSaveable { mutableStateOf("") }
    var gateway by rememberSaveable { mutableStateOf(IpfsGateway.PINATA) }
    var running by remember { mutableStateOf<Job?>(null) }
    var saving by remember { mutableStateOf(false) }
    var result by remember { mutableStateOf<VerifiedIpfs.Result?>(null) }
    var status by remember { mutableStateOf("") }
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val file = result
        if (uri == null || file == null) {
            saving = false
        } else scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val stream = context.contentResolver.openOutputStream(uri, "wt")
                        ?: throw java.io.IOException("Невозможно открыть файл.")
                    stream.use { it.write(file.bytes) }
                }
                status = "Файл сохранён."
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                status = "Не удалось сохранить файл. Проверьте место и повторите."
            } finally {
                saving = false
            }
        }
    }

    SoftCard {
        Text("IPFS · файлы с проверкой CID", style = MaterialTheme.typography.titleMedium)
        Text("Через HTTPS-шлюз по маршруту «Встроенный браузер». Это не P2P-узел.",
            style = MaterialTheme.typography.bodySmall)
        if (!expanded) {
            FilledTonalButton({ expanded = true }, Modifier.fillMaxWidth()) { Text("Открыть IPFS") }
        } else {
            Text("Шлюз видит запрошенные CID и ваш сетевой адрес.", style = MaterialTheme.typography.bodySmall)
            OutlinedTextField(
                value = address,
                onValueChange = { address = it.take(2048); result = null; status = "" },
                modifier = Modifier.fillMaxWidth(),
                label = { Text("CID или ipfs://CID/файл") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
                enabled = running == null && !saving,
            )
            if (address.isBlank()) TextButton(
                onClick = { address = "bafkreif2pall7dybz7vecqka3zo24irdwabwdi4wc55jznaq75q7eaavvu"; status = "" },
                enabled = running == null && !saving,
            ) { Text("Подставить тестовый CID") }
            Text("Шлюз: ${gateway.host}", style = MaterialTheme.typography.bodySmall)
            TextButton(
                onClick = {
                    gateway = if (gateway == IpfsGateway.PINATA) IpfsGateway.FILEBASE else IpfsGateway.PINATA
                    result = null
                    status = ""
                },
                enabled = running == null && !saving,
            ) { Text("Сменить шлюз") }
            if (running != null) {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                TextButton({ running?.cancel() }) { Text("Отменить") }
            } else {
                FilledTonalButton(
                    onClick = {
                        val selected = gateway
                        val input = address
                        result = null
                        status = "Запрашиваю и проверяю блоки…"
                        running = scope.launch {
                            try {
                                val checked = runInterruptible(Dispatchers.IO) {
                                    VerifiedIpfs({ cid, check ->
                                        selected.read(cid, check) { url -> ToolRoutes.open(RoutedArea.BROWSER, url) }
                                    }).download(IpfsAddress.parse(input))
                                }
                                result = checked
                                status = "CID подтверждён · ${checked.bytes.size} байт · блоков: ${checked.blocks}"
                            } catch (e: CancellationException) {
                                status = "Загрузка отменена."
                                throw e
                            } catch (e: IpfsException) {
                                status = e.message.orEmpty()
                            } catch (_: Exception) {
                                status = "Шлюз не ответил или защищённое соединение недоступно. Файл не сохранён."
                            } finally {
                                running = null
                            }
                        }
                    },
                    modifier = Modifier.fillMaxWidth(),
                    enabled = address.isNotBlank() && !saving,
                ) { Text("Получить и проверить") }
            }
            if (status.isNotBlank()) Text(status, style = MaterialTheme.typography.bodySmall)
            result?.let { file ->
                Button(onClick = {
                    saving = true
                    try { save.launch(file.name) }
                    catch (_: Exception) { saving = false; status = "Не удалось открыть выбор папки." }
                }, enabled = !saving, modifier = Modifier.fillMaxWidth()) { Text("Сохранить проверенный файл") }
            }
            Spacer(Modifier.height(2.dp))
        }
    }
}
