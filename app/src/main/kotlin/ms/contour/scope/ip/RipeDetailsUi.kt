@file:OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
package ms.contour.scope.ip

import android.content.Intent
import android.net.Uri
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CancellationException
import ms.contour.scope.design.ContourSheet
import ms.contour.scope.design.InfoRow
import ms.contour.scope.design.MonoBlock
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.copyText
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

internal data class RipeSelection(val resources: List<String>, val localAsn: String = "", val name: String = "",
                                  val geo: String = "", val cityVersion: String = "", val asnVersion: String = "")
private val ripeDetailsRepository = RipeDetailsRepository()
private fun utcLabel(value: String) = if (value.isBlank()) "" else value.take(19).replace('T', ' ') + " UTC"

@Composable
internal fun RipeDetailSheet(selection: RipeSelection, close: () -> Unit) {
    val options = selection.resources.distinct().filter { RipeResource.normalize(it) != null }
    if (options.isEmpty()) return
    var chosen by remember(selection) { mutableStateOf(options.first()) }
    var picking by remember { mutableStateOf(false) }
    ContourSheet(onDismissRequest = close) {
        Column(Modifier.fillMaxWidth().heightIn(max = 650.dp).verticalScroll(rememberScrollState()).padding(horizontal = 14.dp).padding(bottom = 20.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Сверка с RIPE", style = MaterialTheme.typography.titleLarge)
            if (options.size > 1) Box {
                OutlinedButton(onClick = { picking = true }) { Text("$chosen · выбрать из " + options.size) }
                DropdownMenu(expanded = picking, onDismissRequest = { picking = false }) {
                    options.forEach { resource -> DropdownMenuItem(text = { Text(resource) }, onClick = { chosen = resource; picking = false }) }
                }
            }
            if (selection.localAsn.isNotBlank() || selection.geo.isNotBlank() || selection.name.isNotBlank()) SoftCard {
                Text("Локальные данные DB-IP", style = MaterialTheme.typography.titleMedium)
                InfoRow("ASN", selection.localAsn)
                InfoRow("Название сети", selection.name)
                InfoRow("Геолокация", selection.geo, copyable = false)
                InfoRow("City Lite", selection.cityVersion, copyable = false)
                InfoRow("ASN Lite", selection.asnVersion, copyable = false)
                Text("Геолокация приблизительная; ASN относится к началу диапазона, а не обязательно ко всему блоку.",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            RipeDetailsPanel(chosen, selection.localAsn)
            TextButton(onClick = close) { Text("Закрыть") }
        }
    }
}

@Composable
internal fun RipeDetailsPanel(resource: String, localAsn: String = "",
                              loader: suspend (String, Boolean) -> RipeDetails = { q, force -> ripeDetailsRepository.load(q, force) }) {
    val context = LocalContext.current
    val normalized = RipeResource.normalize(resource) ?: return
    var attempt by remember(resource) { mutableIntStateOf(0) }
    var result by remember(resource) { mutableStateOf<RipeDetails?>(null) }
    var busy by remember(resource) { mutableStateOf(true) }
    var failure by remember(resource) { mutableStateOf(false) }
    LaunchedEffect(resource, attempt) {
        busy = true; failure = false; result = null
        try { result = loader(resource, attempt > 0).takeIf { it.resource == normalized } }
        catch (e: CancellationException) { throw e }
        catch (_: Exception) { failure = true }
        finally { busy = false }
    }
    SoftCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(resource, style = MaterialTheme.typography.titleMedium)
                Text("RIPEstat · RIPE Database", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            IconButton(onClick = { copyText(context, resource) }) { Icon(Icons.Rounded.ContentCopy, "Копировать ресурс") }
            IconButton(onClick = { attempt++ }, enabled = !busy) { Icon(Icons.Rounded.Refresh, "Обновить RIPE") }
        }
        if (busy) { LinearProgressIndicator(Modifier.fillMaxWidth()); Text("Сверяем реестр и BGP…", style = MaterialTheme.typography.bodySmall) }
        if (failure || (!busy && result == null)) Text("Не удалось получить сведения RIPE. Локальные данные не изменены.", color = MaterialTheme.colorScheme.error)
        result?.let { details ->
            Text("Получено: " + SimpleDateFormat("dd.MM.yyyy HH:mm", Locale("ru")).format(Date(details.fetchedAt)),
                style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.outline)
            HorizontalDivider()
            Text("Маршрутизация · RIPE RIS", style = MaterialTheme.typography.titleSmall)
            val r = details.routing
            if (r == null) Text("Не подтверждена", color = MaterialTheme.colorScheme.onSurfaceVariant)
            else {
                InfoRow("Снимок BGP", utcLabel(r.measuredAt), copyable = false)
                InfoRow("Видимость", if (r.announced) "Анонс наблюдается" else "Анонс не наблюдался", copyable = false)
                InfoRow("Ресурс", r.resource)
                if (r.covering) Text("Обнаружен покрывающий маршрут, а не точный анонс этого диапазона.", style = MaterialTheme.typography.bodySmall)
                InfoRow("Держатель ASN", r.holder)
                r.origins.forEach { origin -> InfoRow("Источник BGP", listOf(origin.asn, origin.holder).filter(String::isNotBlank).joinToString(" · ")) }
                val comparison = if (normalized.startsWith("AS")) "" else localRipeAgreement(localAsn, r)
                if (comparison.isNotBlank()) Text(comparison, style = MaterialTheme.typography.bodySmall,
                    color = if (r.origins.isNotEmpty() && r.origins.none { it.asn == RipeResource.asn(localAsn) }) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            }
            HorizontalDivider()
            Text("Регистрация ресурса · WHOIS", style = MaterialTheme.typography.titleSmall)
            val reg = details.registration
            if (reg == null) Text("Нет подтверждённой записи для ресурса", style = MaterialTheme.typography.bodySmall)
            else {
                InfoRow("Ресурс в реестре", reg.resource)
                InfoRow("Реестр", reg.registry)
                InfoRow("Имя сети", reg.netName)
                InfoRow("Организация", reg.orgName)
                InfoRow("ID организации", reg.orgHandle)
                InfoRow("Страна ресурса", reg.country)
                InfoRow("Страна организации", reg.organizationCountry)
                InfoRow("Тип организации", reg.organizationType)
                InfoRow("Адрес организации", reg.organizationAddress, copyable = false)
                InfoRow("Статус регистрации", reg.status)
                InfoRow("Регистрация", reg.registered)
                InfoRow("Изменение записи", reg.modified)
                InfoRow("Изменение организации", reg.organizationModified)
            }
            if (details.problems.isNotEmpty()) {
                HorizontalDivider()
                Text(details.problems.joinToString("\n"), color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
            }
            Text("Регистрация и BGP не подтверждают физическое расположение сети или оказание услуг населению.", style = MaterialTheme.typography.bodySmall)
            TextButton(onClick = {
                runCatching { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("https://stat.ripe.net/" + Uri.encode(normalized)))) }
            }) { Text("Открыть в RIPEstat") }
        }
    }
    result?.prefixes?.let { p ->
        var expanded by remember(resource, p.measuredAt) { mutableStateOf(false) }
        SoftCard {
            Text("Наблюдаемые анонсы ASN", style = MaterialTheme.typography.titleMedium)
            Text("IPv4: ${p.ipv4} · IPv6: ${p.ipv6}", style = MaterialTheme.typography.bodyMedium)
            InfoRow("Снимок BGP", utcLabel(p.measuredAt), copyable = false)
            if (!p.complete) Text("Список ограничен или ответ неполный; число может быть неполным.", style = MaterialTheme.typography.bodySmall)
            if (p.prefixes.isEmpty()) Text("В этом снимке список пуст.", style = MaterialTheme.typography.bodySmall)
            else {
                MonoBlock(p.prefixes.take(if (expanded) 200 else 12).joinToString("\n"))
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    TextButton(onClick = { copyText(context, p.prefixes.joinToString("\n"), "Префиксы скопированы") }) { Text("Копировать ${p.prefixes.size}") }
                    if (p.prefixes.size > 12) TextButton(onClick = { expanded = !expanded }) { Text(if (expanded) "Свернуть" else "Показать ещё") }
                }
            }
        }
    }
}
