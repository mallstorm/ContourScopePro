package ms.contour.scope.client

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import ms.contour.scope.ServiceEndpoint
import ms.contour.scope.net.LiveLaunchPermit
import ms.contour.scope.net.LiveClientSocket
import ms.contour.scope.proto.SshClient
import ms.contour.scope.proto.RemoteFs
import java.io.File
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong

/** Exact current-LAN SSH/SFTP session. No reused credentials or persistent trust. */
@Composable
internal fun LiveSshScreen(ep:ServiceEndpoint,permit:LiveLaunchPermit){
    val context=LocalContext.current;val scope=rememberCoroutineScope()
    val epoch=remember{AtomicLong(0)}
    var generation by remember{mutableLongStateOf(0)}
    var client by remember{mutableStateOf<SshClient?>(null)}
    var pending by remember{mutableStateOf<SshClient?>(null)}
    var transport by remember{mutableStateOf<LiveClientSocket?>(null)}
    var fs by remember{mutableStateOf<RemoteFs?>(null)}
    var busy by remember{mutableStateOf(false)}
    var filesBusy by remember{mutableStateOf(false)}
    var shellStarted by remember{mutableStateOf(false)}
    var shellTicket by remember{mutableLongStateOf(0)}
    var filesMode by remember{mutableStateOf(ep.protocol=="SFTP")}
    var error by remember{mutableStateOf("")}
    var output by remember{mutableStateOf("")}
    var command by remember{mutableStateOf("")}
    var keyBytes by remember{mutableStateOf<ByteArray?>(null)}
    var keySelected by remember{mutableStateOf(false)}
    var pickerPending by remember{mutableStateOf(false)}
    val pickerGate=remember{LiveFilePickerGate({android.os.SystemClock.elapsedRealtime()},{epoch.get()},
        {client!=null&&transport?.valid()==true&&permit.valid(ep)},
        {filesMode&&!shellStarted&&!busy&&!filesBusy&&fs!=null},{pickerPending=it})}
    var prompt by remember{mutableStateOf<Pair<Long,String>?>(null)}
    var answers by remember{mutableStateOf<ArrayBlockingQueue<Boolean>?>(null)}
    val scroll=rememberScrollState()
    val terminalBuffer=remember{StringBuilder()}
    fun current(gen:Long,lease:LiveClientSocket)=epoch.get()==gen&&permit.valid(ep)&&lease.valid()
    fun wipeKey(){keyBytes?.fill(0);keyBytes=null;keySelected=false}
    fun stop(){
        generation=epoch.incrementAndGet();pickerGate.cancelAll();answers?.offer(false);answers=null;prompt=null
        transport?.close();transport=null;pending?.revokeTransport();client?.revokeTransport()
        val oldPending=pending;val oldClient=client;val oldFs=fs
        pending=null;client=null;fs=null;busy=false;filesBusy=false;shellStarted=false;shellTicket=0;output="";command="";wipeKey();synchronized(terminalBuffer){terminalBuffer.setLength(0)}
        Thread{runCatching{oldFs?.close()};runCatching{oldPending?.close()};if(oldClient!==oldPending)runCatching{oldClient?.close()}}.start()
    }
    LiveClientLifecycle(permit,::stop,pickerGate::suspendOnce)
    LaunchedEffect(transport,generation){
        val owned=transport?:return@LaunchedEffect
        while(transport===owned){if(pickerGate.expired()||!owned.valid()||!permit.valid(ep)){stop();error="Локальный сеанс или срок выбора документа истёк";break};kotlinx.coroutines.delay(200)}
    }
    LaunchedEffect(output.length){scroll.scrollTo(scroll.maxValue)}
    LaunchedEffect(shellStarted,generation){while(shellStarted){output=synchronized(terminalBuffer){terminalBuffer.toString()};kotlinx.coroutines.delay(100)}}
    val pickKey=rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()){uri:Uri?->
        if(uri!=null&&permit.valid(ep)&&!busy){
            val gen=epoch.get()
            scope.launch{
                val data=withContext(Dispatchers.IO){runCatching{
                    context.contentResolver.openInputStream(uri)?.use{input->
                        val buffer=ByteArray(1048577);var used=0
                        try{while(used<buffer.size){val count=input.read(buffer,used,buffer.size-used);if(count<0)break;if(count>0)used+=count};require(used<=1048576);buffer.copyOf(used)}finally{buffer.fill(0)}
                    }
                }.getOrNull()}
                if(data!=null&&data.isNotEmpty()&&gen==epoch.get()&&permit.valid(ep)&&!busy){wipeKey();keyBytes=data;keySelected=true}
                else{data?.fill(0);if(gen==epoch.get())error="Не удалось прочитать выбранный ключ"}
            }
        }
    }
    fun openFiles(c:SshClient,lease:LiveClientSocket,gen:Long){
        if(!current(gen,lease)||fs!=null||filesBusy)return
        filesBusy=true;error=""
        scope.launch{
            val f=withContext(Dispatchers.IO){runCatching{c.sftp()}.getOrNull()}
            if(current(gen,lease)){filesBusy=false;fs=f;if(f==null)error="Сервер не предоставил файловый канал SFTP"}
            else if(f!=null)withContext(Dispatchers.IO){runCatching{f.close()}}
        }
    }
    fun openShell(c:SshClient,lease:LiveClientSocket,gen:Long){
        if(!current(gen,lease)||shellStarted)return
        val ticket=runCatching{c.reserveShell()}.getOrElse{error="Терминал недоступен";return}
        shellTicket=ticket;shellStarted=true
        Thread{
            val result=runCatching{c.runShell(ticket){chunk->synchronized(terminalBuffer){if(shellTicket==ticket&&current(gen,lease)){terminalBuffer.append(chunk);if(terminalBuffer.length>60000)terminalBuffer.delete(0,terminalBuffer.length-60000)}}}}
            scope.launch{if(shellTicket==ticket&&current(gen,lease)){shellStarted=false;shellTicket=0;output=synchronized(terminalBuffer){terminalBuffer.toString()}+"\n[терминал закрыт]\n";if(result.isFailure)error="Не удалось открыть терминал"}}
        }.start()
    }
    fun switchFiles(c:SshClient,lease:LiveClientSocket,gen:Long){
        if(pickerPending||!current(gen,lease))return
        filesMode=true
        if(shellStarted){shellTicket=0;filesBusy=true;scope.launch{withContext(Dispatchers.IO){c.closeShell()};if(current(gen,lease)){shellStarted=false;filesBusy=false;openFiles(c,lease,gen)}}}
        else openFiles(c,lease,gen)
    }
    val c=client;val lease=transport
    if(c==null||lease==null)Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),verticalArrangement=Arrangement.spacedBy(8.dp)){
        Text("Точный локальный адрес · ${ep.host}:${ep.port}",style=MaterialTheme.typography.titleMedium)
        Text("Ключ сервера подтверждается отдельно для каждого нового локального сеанса. Логин и пароль здесь не сохраняются.",style=MaterialTheme.typography.bodySmall)
        androidx.compose.runtime.key(generation){LoginCard(ep,if(filesMode)"Открыть файлы" else "Подключиться к терминалу",busy,error,
            passwordLabel=if(keySelected)"Пароль от ключа" else "Пароль",allowSavedCredentials=false,extra={
                Row(verticalAlignment=Alignment.CenterVertically){
                    OutlinedButton(onClick={pickKey.launch(arrayOf("*/*"))},enabled=!busy){Text(if(keySelected)"Ключ выбран" else "Войти по ключу")}
                    if(keySelected)TextButton(onClick=::wipeKey,enabled=!busy){Text("Убрать")}
                }
            }){user,password->
                if(user.isBlank()){error="Укажите логин";return@LoginCard}
                val socket=permit.socketLease(ep)?:run{error="Локальная сеть изменилась";return@LoginCard}
                val gen=epoch.incrementAndGet();generation=gen;transport=socket;busy=true;error=""
                val queue=ArrayBlockingQueue<Boolean>(1);answers=queue
                val key=keyBytes?.copyOf();wipeKey()
                val connecting=SshClient(File(context.filesDir,"unused-live-known-hosts"),ep.host,ep.port,user,password,key,socket){message->
                    if(!current(gen,socket))false else{
                        scope.launch{if(current(gen,socket))prompt=gen to message else queue.offer(false)}
                        val okay=try{queue.poll(30,TimeUnit.SECONDS)==true}catch(_:InterruptedException){false}
                        scope.launch{if(prompt?.first==gen)prompt=null}
                        okay&&current(gen,socket)
                    }
                }
                pending=connecting
                scope.launch{
                    val result=withContext(Dispatchers.IO){try{connecting.connect();true}catch(_:Exception){false}finally{key?.fill(0)}}
                    if(!current(gen,socket)){if(epoch.get()==gen){stop();error="Сеанс остановлен или не подтверждён"};withContext(Dispatchers.IO){connecting.close()};return@launch}
                    busy=false;pending=null;answers=null;prompt=null
                    if(!result){socket.close();transport=null;error="Не удалось подтвердить ключ или подключиться";withContext(Dispatchers.IO){connecting.close()};return@launch}
                    client=connecting
                    if(filesMode)openFiles(connecting,socket,gen)else openShell(connecting,socket,gen)
                }
            }}
        if(busy)OutlinedButton(::stop){Text("Отменить подключение")}
    }else Column(Modifier.fillMaxSize()){
        Row(Modifier.fillMaxWidth().padding(8.dp),horizontalArrangement=Arrangement.spacedBy(6.dp),verticalAlignment=Alignment.CenterVertically){
            FilterChip(selected=!filesMode,onClick={filesMode=false;openShell(c,lease,generation)},enabled=!pickerPending&&!filesBusy,label={Text("Терминал")})
            FilterChip(selected=filesMode,onClick={switchFiles(c,lease,generation)},enabled=!pickerPending&&!filesBusy,label={Text("Файлы")})
            TextButton(::stop){Text("Отключиться")}
        }
        if(error.isNotBlank())Text(error,style=MaterialTheme.typography.bodySmall,modifier=Modifier.padding(8.dp))
        if(filesMode){
            val f=fs
            if(filesBusy)CircularProgressIndicator()
            else if(f!=null)androidx.compose.runtime.key(f){FileBrowser(f,Modifier.weight(1f),pickerGate)}
            else OutlinedButton({openFiles(c,lease,generation)}){Text("Открыть канал SFTP")}
        }else{
            Box(Modifier.weight(1f).fillMaxWidth().padding(8.dp).verticalScroll(scroll)){
                Text(output.ifEmpty{"Ждём ответ сервера…"},fontFamily=FontFamily.Monospace,style=MaterialTheme.typography.bodySmall)
            }
            if(!shellStarted)OutlinedButton({openShell(c,lease,generation)}){Text("Открыть терминал")}
            Row(Modifier.fillMaxWidth().padding(6.dp),horizontalArrangement=Arrangement.spacedBy(4.dp)){
                TextButton({if(current(generation,lease))c.send("\u0003")},enabled=shellStarted){Text("Ctrl+C")}
                TextButton({if(current(generation,lease))c.send("\t")},enabled=shellStarted){Text("Tab")}
                TextButton({if(current(generation,lease))c.send("\u001B")},enabled=shellStarted){Text("Esc")}
            }
            Row(Modifier.fillMaxWidth().padding(8.dp),verticalAlignment=Alignment.CenterVertically){
                OutlinedTextField(command,{command=it},Modifier.weight(1f),label={Text("Команда")},singleLine=true)
                Button({if(current(generation,lease)){c.send(command+"\n");command=""}},enabled=shellStarted&&command.isNotBlank()){Text("Отправить")}
            }
        }
    }
    prompt?.let{(gen,message)->
        AlertDialog(onDismissRequest={if(gen==epoch.get()){prompt=null;answers?.offer(false)}},title={Text("Проверить ключ сервера")},text={Text(message)},
            confirmButton={TextButton({val owned=transport;if(gen==epoch.get()&&owned!=null&&current(gen,owned)){prompt=null;answers?.offer(true)}}){Text("Доверять в этом сеансе")}},
            dismissButton={TextButton({if(gen==epoch.get()){prompt=null;answers?.offer(false)}}){Text("Отмена")}})
    }
}
