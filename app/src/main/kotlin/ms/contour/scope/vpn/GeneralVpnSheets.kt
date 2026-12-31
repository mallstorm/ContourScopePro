@file:OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
package ms.contour.scope.vpn

import android.content.ClipboardManager
import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.ContourSheet
import ms.contour.scope.design.SheetHeading
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun GeneralVpnImportSheet(vm: VpnViewModel,
                                  qrScanner: @Composable ((String) -> Unit, () -> Unit) -> Unit,
                                  close: () -> Unit) {
    val context = LocalContext.current
    var raw by remember { mutableStateOf("") }
    var name by remember { mutableStateOf("") }
    var error by remember { mutableStateOf("") }
    var qr by remember { mutableStateOf(false) }
    if(qr) qrScanner({ raw=it; error=""; qr=false }, { qr=false })
    val scope = rememberCoroutineScope()
    val file = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if(uri!=null)scope.launch {
            val loaded=withContext(Dispatchers.IO) { runCatching {
                context.contentResolver.openInputStream(uri)?.use { input ->
                    val out=java.io.ByteArrayOutputStream(); val buffer=ByteArray(8192)
                    while(true) {
                        val n=input.read(buffer); if(n<0)break
                        require(out.size()+n<=2*1024*1024);out.write(buffer,0,n)
                    }
                    out.toString("UTF-8")
                } ?: throw IllegalArgumentException("Файл недоступен")
            } }
            loaded.onSuccess { raw=it;error="" }.onFailure { error="Файл недоступен или больше 2 МБ" }
        }
    }
    ContourSheet(onDismissRequest={if(!vm.generalLoading)close()}) {
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal=20.dp).padding(bottom=24.dp),
            verticalArrangement=Arrangement.spacedBy(10.dp)) {
            SheetHeading("Импорт профилей","HTTPS-подписка, ссылки, JSON или файл WireGuard/OpenVPN",Icons.Rounded.Add,{if(!vm.generalLoading)close()})
            OutlinedTextField(name,{name=it.take(60)},label={Text("Название подписки (необязательно)")},singleLine=true,modifier=Modifier.fillMaxWidth(),enabled=!vm.generalLoading)
            OutlinedTextField(raw,{if(it.length<=2*1024*1024)raw=it},label={Text("HTTPS-ссылка, профили или файл конфигурации")},
                minLines=4,maxLines=7,modifier=Modifier.fillMaxWidth(),enabled=!vm.generalLoading)
            Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick={
                    val clip=(context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).primaryClip
                    val text=clip?.takeIf {it.itemCount>0}?.getItemAt(0)?.coerceToText(context)?.toString().orEmpty()
                    if(text.length<=2*1024*1024)raw=text else error="Слишком большой текст"
                },enabled=!vm.generalLoading,modifier=Modifier.weight(1f)){Text("Из буфера")}
                OutlinedButton(onClick={file.launch(arrayOf("text/*","application/json","application/octet-stream"))},
                    enabled=!vm.generalLoading,modifier=Modifier.weight(1f)){Text("Из файла")}
            }
            TextButton(onClick={qr=true},enabled=!vm.generalLoading){Icon(Icons.Rounded.QrCodeScanner,null);Text("Сканировать QR-код")}
            Text("Подписка загружается только по вашему нажатию, со стандартной проверкой TLS. Ссылка хранится зашифрованной. Профили добавляются без смены работающего VPN.",
                style=MaterialTheme.typography.bodySmall)
            Text("Xray: VLESS, VMess, Trojan, Shadowsocks, SOCKS5, HTTP CONNECT и JSON. sing-box: Hysteria2, TUIC, AnyTLS, WireGuard, OpenVPN (эксп.). До 500 профилей. Импорт не подтверждает доступность сервера.",
                style=MaterialTheme.typography.labelSmall)
            if(error.isNotEmpty())Text(error,color=MaterialTheme.colorScheme.error)
            Button(onClick={vm.importGeneral(raw,name){ issue->if(issue==null)close() else error=issue }},
                enabled=raw.isNotBlank()&&!vm.generalLoading,modifier=Modifier.fillMaxWidth()) {
                if(vm.generalLoading)CircularProgressIndicator(Modifier.size(17.dp),strokeWidth=2.dp)
                Text(if(vm.generalLoading)"Загружаю…" else "Импортировать",Modifier.padding(start=6.dp))
            }
        }
    }
}

@Composable
internal fun GeneralVpnSourcesSheet(vm: VpnViewModel, close: () -> Unit, add: () -> Unit) {
    var remove by remember { mutableStateOf<GeneralVpnSource?>(null) }
    ContourSheet(onDismissRequest=close) {
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal=20.dp).padding(bottom=24.dp),
            verticalArrangement=Arrangement.spacedBy(10.dp)) {
            SheetHeading("Подписки","Общий VPN · защищённые ссылки",Icons.Rounded.Link,close)
            Text("Обновление не удаляет старые профили и не переключает VPN. Исчезнувшие из ответа серверы останутся в ручном списке.",
                style=MaterialTheme.typography.bodySmall)
            if(vm.generalSources.isEmpty())Text("Подписок пока нет")
            vm.generalSources.forEach { s ->
                OutlinedCard(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp)) {
                        Text(s.name,style=MaterialTheme.typography.titleSmall,maxLines=1,overflow=TextOverflow.Ellipsis)
                        Text(s.host+" · профилей: "+s.count,style=MaterialTheme.typography.bodySmall,maxLines=1,overflow=TextOverflow.Ellipsis)
                        Text("Обновлено: "+java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT,java.text.DateFormat.SHORT).format(java.util.Date(s.updatedAt)),
                            style=MaterialTheme.typography.labelSmall)
                        Row {
                            TextButton(onClick={vm.refreshGeneral(s.id)},enabled=!vm.generalLoading){Text("Обновить")}
                            TextButton(onClick={remove=s},enabled=!vm.generalLoading){Text("Удалить подписку")}
                        }
                    }
                }
            }
            Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick={vm.refreshGeneral()},enabled=!vm.generalLoading&&vm.generalSources.isNotEmpty(),modifier=Modifier.weight(1f)){Text("Обновить все")}
                Button(onClick=add,enabled=!vm.generalLoading,modifier=Modifier.weight(1f)){Text("Добавить")}
            }
        }
    }
    remove?.let { s -> AlertDialog(onDismissRequest={remove=null},title={Text("Удалить подписку?")},
        text={Column {
            Text("По умолчанию удалится только ссылка на «"+s.name+"». Все импортированные профили сохранятся.")
            TextButton(onClick={vm.removeGeneralSource(s.id,true);remove=null},enabled=!vm.active&&!vm.busy){
                Text("Удалить также непересекающиеся профили")
            }
            Text("Выбранный профиль, резерв, избранные и общие с другими подписками останутся.",style=MaterialTheme.typography.bodySmall)
        }},
        confirmButton={TextButton(onClick={vm.removeGeneralSource(s.id);remove=null}){Text("Удалить")}},
        dismissButton={TextButton(onClick={remove=null}){Text("Отмена")}}) }
}
