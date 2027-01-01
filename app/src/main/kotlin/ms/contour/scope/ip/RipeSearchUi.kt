package ms.contour.scope.ip

import androidx.compose.foundation.layout.*
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ChevronRight
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import ms.contour.scope.RipeStatClient
import ms.contour.scope.design.SoftCard

/** RIPE Database name search, separate from the local DB-IP results. No speculative ASN assignment. */
@Composable
internal fun RipeNameSearch(query: String, onAsn: (RipeSearchHit) -> Unit) {
    val scope = rememberCoroutineScope()
    var term by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    var hits by remember { mutableStateOf<List<RipeSearchHit>?>(null) }
    var parent by remember { mutableStateOf<RipeSearchHit?>(null) }
    var children by remember { mutableStateOf<List<RipeSearchHit>?>(null) }
    fun search() {
        val q = query.trim()
        if (q.length !in 2..80 || busy) return
        term = q; busy = true; error = ""; hits = null; parent = null; children = null
        scope.launch {
            try { hits = runInterruptible(Dispatchers.IO) { RipeDetailsParser.search(RipeStatClient.detailSearch(q)) } }
            catch (e: CancellationException) { throw e }
            catch (_: Exception) { error = "Поиск RIPE недоступен или записи не найдены" }
            finally { busy = false }
        }
    }
    fun expand(hit: RipeSearchHit) {
        if (busy) return
        parent = hit; children = null; error = ""; busy = true
        scope.launch {
            try { children = runInterruptible(Dispatchers.IO) { RipeDetailsParser.search(RipeStatClient.detailOrganizationAsns(hit.orgHandle), hit.orgHandle) } }
            catch (e: CancellationException) { throw e }
            catch (_: Exception) { error = "Не удалось получить связанные ASN" }
            finally { busy = false }
        }
    }
    if (RipeResource.asn(query) == null) OutlinedButton(onClick = ::search,
        enabled = !busy && query.trim().length in 2..80, modifier = Modifier.fillMaxWidth()) { Text("Поиск названия в RIPE Database") }
    if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
    if (error.isNotBlank()) Text(error, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
    hits?.let { list ->
        SoftCard {
            Text("RIPE Database · $term", style = MaterialTheme.typography.titleSmall)
            Text("До 30 совпадений в реестре; наличие регистрации не доказывает действующий BGP-анонс.", style = MaterialTheme.typography.bodySmall)
            if (list.isEmpty()) Text("Совпадений нет.")
            list.forEach { hit ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(hit.label, style = MaterialTheme.typography.bodyMedium)
                        Text(listOf(hit.asn, hit.orgHandle, hit.country).filter(String::isNotBlank).joinToString(" · "), style = MaterialTheme.typography.labelSmall)
                    }
                    TextButton(onClick = { if (hit.asn.isNotBlank()) onAsn(hit) else expand(hit) }, enabled = !busy) {
                        Text(if (hit.asn.isNotBlank()) "Сверить" else "ASN"); Icon(Icons.Rounded.ChevronRight, null, Modifier.size(16.dp))
                    }
                }
            }
            parent?.let { org ->
                HorizontalDivider()
                Text("ASN организации: " + org.label, style = MaterialTheme.typography.titleSmall)
                children?.let { rows ->
                    if (rows.isEmpty()) Text("Связанных ASN в RIPE не найдено.")
                    rows.forEach { hit -> TextButton(onClick = { onAsn(hit) }) { Text(hit.asn + " · " + hit.label) } }
                }
            }
        }
    }
}
