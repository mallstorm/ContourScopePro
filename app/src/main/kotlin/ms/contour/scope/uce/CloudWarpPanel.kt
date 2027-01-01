package ms.contour.scope.uce

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import ms.contour.scope.design.SoftCard
import ms.contour.scope.design.toast
import ms.contour.scope.dpi.trafficBytes

/** The cloud gateway shares the existing route/credential store and single Android tunnel.
 *  An imported profile is never labelled connected until actual WARP egress is verified. */
@Composable
internal fun CloudWarpPanel(engine: UceEngine, routes: List<AppRoute>, state: AppRoutesState) {
    val profiles by engine.query(emptyList<ServerRecord>()) { db.cloudWarpProfiles() }
    val profileIds = profiles.map { it.id }.toSet()
    val selected = routes.filter { it.enabled && it.effectiveServerId in profileIds }
    val active = state.phase == AppRoutesPhase.ON && state.health.values.any { it.serverId in profileIds && it.ok == true }
    val failed = state.health.values.any { it.serverId in profileIds && it.ok == false }
    val up = state.warpTraffic.values.fold(0L) { old, v -> old + v.up.coerceAtMost(Long.MAX_VALUE-old) }
    val down = state.warpTraffic.values.fold(0L) { old, v -> old + v.down.coerceAtMost(Long.MAX_VALUE-old) }
    var open by remember { mutableStateOf(false) }
    SoftCard(padding = 8.dp) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Облачный шлюз · WARP", style = MaterialTheme.typography.titleSmall)
                Text(when {
                    active -> "Подтверждён · ↓ ${trafficBytes(down)} ↑ ${trafficBytes(up)}"
                    failed -> "Выход WARP не подтверждён"
                    selected.isNotEmpty() -> "Выбрано приложений: ${selected.sumOf { it.apps.size }} · ожидает запуска"
                    profiles.isNotEmpty() -> "Профилей: ${profiles.size} · выберите маршрут"
                    else -> "Cloudflare · без своего VPS"
                },style = MaterialTheme.typography.bodySmall)
            }
            TextButton(onClick = { open = true }) { Text(if (profiles.isEmpty()) "Добавить" else "Профили") }
        }
    }
    if (open) CloudWarpDialog(engine, profiles, state.phase == AppRoutesPhase.ON, onClose = { open = false }, activeIds = state.health.values.map { it.serverId }.toSet())
}

@Composable
internal fun CloudWarpDialog(engine: UceEngine, profiles: List<ServerRecord>, online: Boolean,
                             onClose: () -> Unit, activeIds: Set<Long> = emptySet(), onChoose: ((Long) -> Unit)? = null) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    var message by remember { mutableStateOf("") }
    var consent by remember { mutableStateOf(false) }
    var repeatFor by remember { mutableStateOf<Boolean?>(null) }
    var repeatConsent by remember { mutableStateOf(false) }
    fun enroll(masque:Boolean,retry:Boolean=false) {
        if (busy || !consent) return
        busy = true
        repeatFor=null;repeatConsent=false
        scope.launch {
            val result = withContext(Dispatchers.IO) { runCatching { if(masque) CloudMasque.enroll(engine,retry) else CloudWarpEnrollment.enroll(engine,retry) } }
            busy = false
            result.onSuccess { id ->
                message = "Устройство зарегистрировано. Подключение WARP требует реальной проверки."
                if (onChoose != null) { onChoose(id); onClose() }
            }.onFailure { error ->
                val problem=error as? CloudEnrollmentProblem
                message = problem?.message ?: "Не удалось получить профиль WARP. Импортируйте .conf или JSON."
                if(problem?.uncertain == true) repeatFor=masque
            }
        }
    }
    fun read(uri: android.net.Uri) {
        if (busy) return
        repeatFor=null;repeatConsent=false
        busy = true
        scope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val data = context.contentResolver.openInputStream(uri)?.use { input ->
                        val out = java.io.ByteArrayOutputStream()
                        val buffer = ByteArray(2048)
                        while (out.size() <= 12000) {
                            val n = input.read(buffer)
                            if (n < 0) break
                            if (n > 0) out.write(buffer, 0, n)
                        }
                        out.toByteArray()
                    }
                        ?: error("Не удалось открыть файл")
                    require(data.size <= 12000) { "Файл больше 12 КБ" }
                    engine.importCloudWarp(data.toString(Charsets.UTF_8))
                }
            }
            busy = false
            result.onSuccess { id ->
                message = "Профиль сохранён. Для подключения выберите его в карточке."
                if (onChoose != null) { onChoose(id); onClose() }
            }.onFailure { message = "Не удалось импортировать профиль. Проверьте формат .conf/JSON и адрес Cloudflare." }
        }
    }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let(::read)
    }
    AlertDialog(
        onDismissRequest = { if (!busy) onClose() },
        title = { Text("Облачный шлюз · WARP") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Cloudflare WARP. Импортируйте индивидуальный WireGuard .conf или JSON usque, либо зарегистрируйте бесплатное устройство. Ничего не оплачивается в Контуре.")
                Text("MASQUE автоматически проверяет HTTP/3, затем HTTP/2. Ключи хранятся в зашифрованном каталоге.", style = MaterialTheme.typography.bodySmall)
                profiles.forEach { p ->
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(p.name,style = MaterialTheme.typography.titleSmall)
                            Text("${p.endpoint} · ${p.status.title}",style = MaterialTheme.typography.bodySmall)
                        }
                        if (onChoose != null) TextButton(onClick = { onChoose(p.id); onClose() }) { Text("Выбрать") }
                        else TextButton(onClick = {
                            if (online && p.id in activeIds) AppRouteService.checkNow(context)
                            else if (online) toast(context,"Выберите профиль в карточке и примените настройки")
                            else if (!engine.recheck(longArrayOf(p.id))) toast(context,"Дождитесь завершения проверки")
                        }) { Text("Проверить") }
                    }
                }
                if (profiles.none { it.protocol == Protocol.WIREGUARD } || profiles.none(CloudMasque::isProfile)) {
                    Text("Экспериментальная регистрация бесплатного устройства. Неофициальная совместимость; Cloudflare может отклонить запрос.")
                    TextButton(onClick = { runCatching { context.startActivity(android.content.Intent(android.content.Intent.ACTION_VIEW,android.net.Uri.parse(CloudWarpEnrollment.TERMS))) } }) { Text("Условия Cloudflare") }
                    Row(verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                        Checkbox(checked=consent,onCheckedChange={ consent=it },enabled=!busy)
                        Text("Я прочитал условия и согласен зарегистрировать устройство")
                    }
                    if (profiles.none { it.protocol == Protocol.WIREGUARD })
                        FilledTonalButton(onClick = { enroll(false) }, enabled = consent && !busy) { Text("Создать WireGuard") }
                    if (profiles.none(CloudMasque::isProfile))
                        FilledTonalButton(onClick = { enroll(true) }, enabled = consent && !busy) { Text("Создать MASQUE") }
                }
                if (message.isNotEmpty()) Text(message,style = MaterialTheme.typography.bodySmall)
                repeatFor?.let { masque ->
                    Row(verticalAlignment=androidx.compose.ui.Alignment.CenterVertically) {
                        Checkbox(checked=repeatConsent,onCheckedChange={repeatConsent=it},enabled=!busy)
                        Text("Разрешаю одну новую бесплатную регистрацию: предыдущее устройство могло быть создано")
                    }
                    TextButton(onClick={enroll(masque,true)},enabled=consent && repeatConsent && !busy) {
                        Text(if(masque) "Повторить MASQUE" else "Повторить WireGuard")
                    }
                }
                if (busy) LinearProgressIndicator(Modifier.fillMaxWidth())
            }
        },
        confirmButton = { TextButton(onClick = { launcher.launch(arrayOf("*/*")) }, enabled = !busy) { Text("Импорт профиля") } },
        dismissButton = { TextButton(onClick = onClose, enabled = !busy) { Text("Закрыть") } }
    )
}
