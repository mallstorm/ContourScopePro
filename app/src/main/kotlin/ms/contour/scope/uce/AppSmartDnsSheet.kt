@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package ms.contour.scope.uce

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.smartdns.DnsCatalog
import ms.contour.scope.smartdns.SmartDnsClient

@Composable
internal fun AppSmartDnsDialog(initial: AppSmartDns?, packages: List<String>, dismiss: () -> Unit, save: (AppSmartDns) -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var catalog by remember { mutableStateOf<DnsCatalog?>(null) }
    var provider by remember { mutableStateOf(initial?.providerId.orEmpty()) }
    val suggested = remember(packages) { AppSmartDns.suggestedDomains(packages) }
    var automatic by remember { mutableStateOf(AppSmartDns.initialAutomatic(initial, packages)) }
    var advanced by remember { mutableStateOf(!automatic) }
    var domains by remember { mutableStateOf((initial?.domains ?: suggested).joinToString("\n")) }
    var busy by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    LaunchedEffect(Unit) {
        catalog = withContext(Dispatchers.IO) { runCatching { SmartDnsClient.loadOrRefresh(context, initial?.providerId) }.getOrNull() }
        if (provider.isBlank()) provider = catalog?.providers?.firstOrNull { it.doh != null && it.id != "comss-one" }?.id.orEmpty()
    }
    val rows = catalog?.providers.orEmpty().filter { it.doh != null && it.id != "comss-one" }
    val selected = rows.firstOrNull { it.id == provider }
    val scopeText = if (automatic) suggested.joinToString("\n") else domains
    val parsed = AppSmartDns.parse(provider, scopeText, automatic)
    val valid = parsed != null && selected != null &&
        (if (automatic) suggested.isNotEmpty() else domains.isBlank() || parsed.domains.isNotEmpty())
    AlertDialog(
        onDismissRequest = dismiss,
        title = { Text("Smart DNS") },
        text = {
            Column(Modifier.heightIn(max = 440.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Приложения этой карточки выходят через сеть телефона без прокси. DNS для выбранных доменов направляется провайдеру.")
                Text("Домены известных приложений подбираются автоматически. Разные провайдеры могут использовать разные домены; пересекающиеся зоны должны иметь одного провайдера.", style = MaterialTheme.typography.bodySmall)
                Text("Домены", style = MaterialTheme.typography.titleSmall)
                if (automatic) {
                    Text("Автоматически · ${suggested.size} доменов", style = MaterialTheme.typography.bodyMedium)
                    if (suggested.isNotEmpty()) Text(suggested.joinToString(", "), style = MaterialTheme.typography.bodySmall)
                    else Text("Для этого приложения нужен свой список доменов.", color = MaterialTheme.colorScheme.error)
                } else {
                    Text("Вручную · ${parsed?.domains?.size ?: 0} доменов", style = MaterialTheme.typography.bodyMedium)
                }
                TextButton(onClick = { advanced = !advanced }) {
                    Text(if (advanced) "Скрыть расширенные настройки" else "Расширенные настройки")
                }
                if (advanced) {
                    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        FilterChip(selected = automatic, enabled = suggested.isNotEmpty(), onClick = { automatic = true },
                            label = { Text("Автоматически") })
                        FilterChip(selected = !automatic, onClick = {
                            if (automatic) domains = suggested.joinToString("\n")
                            automatic = false
                        }, label = { Text("Вручную") })
                    }
                    if (!automatic) {
                        FlowRow(horizontalArrangement = Arrangement.spacedBy(2.dp)) {
                            listOf("ChatGPT" to AppSmartDns.chatGpt, "Gemini" to AppSmartDns.gemini, "Claude" to AppSmartDns.claude,
                                "Grok" to AppSmartDns.grok, "Copilot" to AppSmartDns.copilot).forEach { (label, names) ->
                                TextButton(onClick = { domains = (AppRoutes.parseSites(domains) + names).distinct().joinToString("\n") },
                                    contentPadding = PaddingValues(horizontal = 5.dp)) { Text(label) }
                            }
                        }
                        OutlinedTextField(domains, { domains = it }, Modifier.fillMaxWidth(),
                            placeholder = { Text("Пусто = все домены в режиме только Smart DNS") }, minLines = 2, maxLines = 4)
                    }
                }
                TextButton(onClick = {
                    busy = true
                    scope.launch {
                        try {
                            val latest = withContext(Dispatchers.IO) {
                                val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
                                val network = cm.activeNetwork ?: error("Нет сети")
                                val cap = cm.getNetworkCapabilities(network) ?: error("Нет сети")
                                check(!cap.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) { "Для обновления сначала выключите VPN" }
                                SmartDnsClient.refresh(context, network)
                            }
                            catalog = latest
                            if (latest.providers.none { it.id == provider && it.doh != null }) provider = ""
                            error = ""
                        } catch (e: kotlinx.coroutines.CancellationException) { throw e }
                        catch (e: Exception) { error = e.message ?: "Не удалось обновить список" }
                        finally { busy = false }
                    }
                }, enabled = !busy) { Text(if (busy) "Обновляю…" else "Обновить из GitHub") }
                if (rows.isEmpty()) Text("Нет включённых DNS. Обновите каталог или включите провайдера в разделе Smart DNS → DNS.", color = MaterialTheme.colorScheme.error)
                if (error.isNotEmpty()) Text(error, color = MaterialTheme.colorScheme.error)
                rows.forEach { item ->
                    Row(Modifier.fillMaxWidth(), verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                        RadioButton(selected = item.id == provider, onClick = { provider = item.id })
                        TextButton(onClick = { provider = item.id }) { Text(item.name) }
                    }
                }
                selected?.notice?.let { Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error) }

            }
        },
        confirmButton = { TextButton(enabled = valid, onClick = { parsed?.let(save) }) { Text("Сохранить") } },
        dismissButton = { TextButton(onClick = dismiss) { Text("Отмена") } }
    )
}
