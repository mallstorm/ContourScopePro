@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
package ms.contour.scope.client
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.text.input.KeyboardType
import kotlinx.coroutines.*
import ms.contour.scope.ServiceEndpoint
import ms.contour.scope.design.*
import ms.contour.scope.net.LiveLaunchPermit
import ms.contour.scope.proto.Snmp
private val liveSnmpBranches = listOf("Об устройстве" to "1.3.6.1.2.1.1", "Сетевые порты" to "1.3.6.1.2.1.2.2.1.2", "Состояние портов" to "1.3.6.1.2.1.2.2.1.8", "Адреса" to "1.3.6.1.2.1.4.20.1.1", "Память и диски" to "1.3.6.1.2.1.25.2.3.1.3")
private val liveSnmpNames = mapOf("1.3.6.1.2.1.1.1.0" to "Описание", "1.3.6.1.2.1.1.3.0" to "Работает без перезагрузки", "1.3.6.1.2.1.1.4.0" to "Контакт", "1.3.6.1.2.1.1.5.0" to "Имя", "1.3.6.1.2.1.1.6.0" to "Расположение", "1.3.6.1.2.1.1.2.0" to "Тип оборудования")
@Composable
internal fun LiveSnmpScreen(ep: ServiceEndpoint,livePermit:LiveLaunchPermit) {
    val scope = rememberCoroutineScope()
    var community by remember { mutableStateOf("") }
    var oid by remember { mutableStateOf(liveSnmpBranches[0].second) }
    var busy by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    var rows by remember { mutableStateOf<List<Snmp.VarBind>?>(null) }
    var generation by remember{mutableLongStateOf(0)}
    var active by remember{mutableStateOf<ms.contour.scope.net.LiveUdpScope?>(null)}
    var job by remember{mutableStateOf<kotlinx.coroutines.Job?>(null)}
    var capped by remember{mutableStateOf(false)}
    var resultOid by remember{mutableStateOf("")}
    fun stop(){generation++;active?.close();active=null;job?.cancel();job=null;busy=false;rows=null;capped=false;community="";resultOid=""}
    LiveClientLifecycle(livePermit,::stop)
    fun run(walk:Boolean){
        if(busy)return
        val lease=livePermit.udpScope(ep)
        if(lease==null||community.isEmpty()){lease?.close();error="Введите слово доступа и проверьте актуальность локального наблюдения";return}
        val gen=++generation;val word=community;val requested=oid;active=lease;busy=true;error="";rows=null;capped=false
        job=scope.launch{
            val result=withContext(Dispatchers.IO){runCatching{
                try{ms.contour.scope.proto.LiveSnmp.read(lease,ep.host,ep.port,word,requested,walk)}
                finally{lease.close()}
            }}
            if(gen==generation&&livePermit.valid(ep)){
                result.onSuccess{rows=it.rows;capped=it.capped;resultOid=requested}.onFailure{error="Чтение SNMP не завершено: проверьте доступ и ответ устройства"}
                busy=false;active=null;job=null
            }
        }
    }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp)) {
        SoftCard {
            Text(ep.displayName.ifEmpty { ep.host }, style = MaterialTheme.typography.titleMedium)
            Text("Только чтение: приложение ничего не меняет на устройстве.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            SecretField(community, { community = it }, "Слово доступа (community)", secret=true)
            Text("SNMPv2c: слово доступа передаётся без шифрования. До 64 значений, не более 30 секунд.",style=MaterialTheme.typography.labelSmall)
            FlowRow(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                liveSnmpBranches.forEach { (title, value) -> FilterChip(selected = oid == value, onClick = { oid = value }, label = { Text(title) }) }
            }
            SecretField(oid, { oid = it }, "Ветка (OID)", keyboard = KeyboardType.Ascii)
            Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { run(true) }, enabled = !busy, modifier = Modifier.weight(1f)) { Text(if (busy) "Читаем…" else "Прочитать ветку") }
                OutlinedButton(onClick = { run(false) }, enabled = !busy) { Text("Одно значение") }
            }
        }
        if (error.isNotEmpty()) { Spacer(Modifier.height(10.dp)); ErrorCard(error) }
        if(busy)OutlinedButton(::stop){Text("Остановить чтение")}
        if(capped)Text("Достигнут предел 64 значений; ветка может содержать дополнительные записи.")
        rows?.let { list ->
            SectionTitle("Получено значений: ${list.size}")
            Text("OID запроса: $resultOid",style=MaterialTheme.typography.labelSmall)
            if (list.isNotEmpty()) SoftCard(padding = 12.dp) {
                list.forEach { v -> InfoRow(liveSnmpNames[v.oid] ?: v.oid, v.value.ifEmpty { "—" }, mono = liveSnmpNames[v.oid] == null) }
            }
        }
    }
}

