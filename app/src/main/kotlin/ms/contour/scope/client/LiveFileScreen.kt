package ms.contour.scope.client

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.ServiceEndpoint
import ms.contour.scope.net.LiveLaunchPermit
import ms.contour.scope.net.LiveFileSocketScope
import ms.contour.scope.proto.FtpFs
import ms.contour.scope.proto.WebDavFs
import ms.contour.scope.proto.LiveWebDavListing
import ms.contour.scope.proto.RemoteFs
import java.util.concurrent.atomic.AtomicLong

/** Explicit current-LAN FTP/FTPS/WebDAV; ordinary/manual clients keep their existing route. */
@Composable
internal fun LiveFileScreen(ep:ServiceEndpoint,permit:LiveLaunchPermit){
    val ui=rememberCoroutineScope()
    val epoch=remember{AtomicLong(0)}
    var generation by remember{mutableLongStateOf(0)}
    var transport by remember{mutableStateOf<LiveFileSocketScope?>(null)}
    var fs by remember{mutableStateOf<RemoteFs?>(null)}
    var pending by remember{mutableStateOf<RemoteFs?>(null)}
    var busy by remember{mutableStateOf(false)}
    var error by remember{mutableStateOf("")}
    var root by remember{mutableStateOf("/")}
    val requiredTls=ep.protocol=="FTPS"||ep.uri.startsWith("webdavs://")
    var tls by remember{mutableStateOf(requiredTls||ep.protocol=="WEBDAV"&&ep.port in setOf(443,8443))}
    var implicit by remember{mutableStateOf(ep.port==990)}
    var pickerPending by remember{mutableStateOf(false)}
    val gate=remember{LiveFilePickerGate({android.os.SystemClock.elapsedRealtime()},{epoch.get()},
        {fs!=null&&transport?.valid()==true&&permit.valid(ep)},
        {fs!=null&&!busy},{pickerPending=it})}
    fun current(gen:Long,owned:LiveFileSocketScope)=epoch.get()==gen&&permit.valid(ep)&&owned.valid()
    fun stop(){
        generation=epoch.incrementAndGet();gate.cancelAll();transport?.close();transport=null
        val old=fs;val connecting=pending;fs=null;pending=null;busy=false
        Thread{runCatching{old?.close()};if(connecting!==old)runCatching{connecting?.close()}}.start()
    }
    LiveClientLifecycle(permit,::stop,gate::suspendOnce)
    LaunchedEffect(transport,generation){
        val owned=transport?:return@LaunchedEffect
        while(transport===owned){if(gate.expired()||!owned.valid()||!permit.valid(ep)){stop();error="Локальный файловый сеанс остановлен";break};kotlinx.coroutines.delay(200)}
    }
    val currentFs=fs
    if(currentFs==null)Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),verticalArrangement=Arrangement.spacedBy(8.dp)){
        Text("${ep.protocol} · ${ep.host}:${ep.port}",style=MaterialTheme.typography.titleLarge)
        Text("Только выбранный локальный адрес; логин и пароль не сохраняются.",style=MaterialTheme.typography.bodySmall)
        androidx.compose.runtime.key(generation){LoginCard(ep,"Открыть файлы",busy,error,allowSavedCredentials=false,
            userLabel=if(ep.protocol=="WEBDAV")"Логин (если нужен)" else "Логин (пусто — анонимный)",extra={
                if(ep.protocol=="FTPS"){
                    Row(verticalAlignment=Alignment.CenterVertically){Text(if(implicit)"TLS сразу (implicit)" else "AUTH TLS (explicit)",Modifier.weight(1f));Switch(implicit,{implicit=it},enabled=!busy)}
                    Text("Сертификат проверяется до отправки логина; без перехода на открытый FTP.",style=MaterialTheme.typography.labelSmall)
                }
                if(ep.protocol=="WEBDAV"){
                    OutlinedTextField(root,{root=it},Modifier.fillMaxWidth(),enabled=!busy,singleLine=true,label={Text("Путь WebDAV на этом адресе")})
                    Row(verticalAlignment=Alignment.CenterVertically){Text("HTTPS / TLS",Modifier.weight(1f));Switch(tls,{tls=it},enabled=!requiredTls&&!busy)}
                }
                if(!tls)Text("Без TLS пароль и файлы передаются открыто. Используйте защищённую сеть.",style=MaterialTheme.typography.labelSmall)
            }){user,password->
                if(ep.protocol=="WEBDAV"&&runCatching{LiveWebDavListing.path(root,root)}.isFailure){error="Укажите абсолютный путь на выбранном адресе";return@LoginCard}
                val owned=permit.fileSocketScope(ep)?:run{error="Локальное наблюдение устарело";return@LoginCard}
                val gen=epoch.incrementAndGet();generation=gen;transport=owned;busy=true;error=""
                val candidate:RemoteFs=if(ep.protocol=="WEBDAV")WebDavFs(ep.host,ep.port,tls,user,password,root,owned)
                    else FtpFs(ep.host,ep.port,ep.protocol=="FTPS",user,password,owned,implicit)
                pending=candidate
                ui.launch{
                    val okay=withContext(Dispatchers.IO){runCatching{if(candidate is FtpFs)candidate.connect();true}.getOrDefault(false)}
                    if(!current(gen,owned)){if(gen==epoch.get()){stop();error="Не удалось подтвердить локальный сеанс"};withContext(Dispatchers.IO){runCatching{candidate.close()}};return@launch}
                    busy=false;pending=null
                    if(okay)fs=candidate else{owned.close();transport=null;error="Не удалось открыть файловый сервис";withContext(Dispatchers.IO){runCatching{candidate.close()}}}
                }
            }}
        if(busy)OutlinedButton(::stop){Text("Отменить подключение")}
    }else Column(Modifier.fillMaxSize()){
        Row(Modifier.fillMaxWidth().padding(8.dp),verticalAlignment=Alignment.CenterVertically){
            Text("Файлы · ${ep.host}",Modifier.weight(1f),style=MaterialTheme.typography.titleMedium)
            if(pickerPending)Text("Выбор документа",style=MaterialTheme.typography.labelSmall)
            TextButton(::stop){Text("Отключиться")}
        }
        androidx.compose.runtime.key(currentFs){FileBrowser(currentFs,Modifier.weight(1f),gate)}
    }
}
