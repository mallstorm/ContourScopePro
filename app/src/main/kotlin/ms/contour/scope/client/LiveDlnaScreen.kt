package ms.contour.scope.client
import android.content.Intent
import android.net.Uri
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*
import ms.contour.scope.ServiceEndpoint
import ms.contour.scope.PlayerActivity
import ms.contour.scope.net.LiveLaunchPermit
import ms.contour.scope.net.LiveFileSocketScope
import ms.contour.scope.net.LocalDiscoveryPolicy
import ms.contour.scope.proto.LiveDlna
import java.net.URI

@Composable
internal fun LiveDlnaScreen(ep:ServiceEndpoint,permit:LiveLaunchPermit){
    val context=LocalContext.current;val scope=rememberCoroutineScope()
    var page by remember{mutableStateOf<LiveDlna.Page?>(null)};var stack by remember{mutableStateOf(listOf("0" to "Медиатека"))}
    var generation by remember{mutableLongStateOf(0)};var active by remember{mutableStateOf<LiveFileSocketScope?>(null)}
    var job by remember{mutableStateOf<Job?>(null)};var busy by remember{mutableStateOf(false)};var status by remember{mutableStateOf("")}
    fun stop(){generation++;active?.close();active=null;job?.cancel();job=null;busy=false;page=null;stack=listOf("0" to "Медиатека");status=""}
    LiveClientLifecycle(permit,::stop)
    fun browse(path:List<Pair<String,String>>,start:Int=0){
        val id=path.last().first
        if(busy||!permit.valid(ep)||!LiveDlna.validType(ep.service))return
        val control=LocalDiscoveryPolicy.endpoint(ep.uri,ep.host)?:return
        val lease=permit.fileSocketScope(ep)?:return
        val gen=++generation;active=lease;busy=true;status="";page=null
        job=scope.launch{
            val result=withContext(Dispatchers.IO){runCatching{try{LiveDlna.read(lease,control,ep.service,id,start)}finally{lease.close()}}}
            if(gen==generation&&permit.valid(ep)){
                busy=false;active=null;job=null
                result.onSuccess{page=it;stack=path}.onFailure{status="Медиатека не ответила или ответ не прошёл проверку"}
            }
        }
    }
    Column(Modifier.fillMaxSize().padding(16.dp),verticalArrangement=Arrangement.spacedBy(8.dp)){
        Text("DLNA · ${ep.host}",style=MaterialTheme.typography.titleMedium)
        Text("Только чтение выбранной медиатеки. Оба проигрывателя используют системную сеть Android; адрес передаётся только по нажатию.",style=MaterialTheme.typography.bodySmall)
        Row(horizontalArrangement=Arrangement.spacedBy(8.dp)){
            Button({browse(listOf("0" to "Медиатека"))},enabled=!busy){Text("Открыть медиатеку")}
            if(busy)OutlinedButton(::stop){Text("Стоп")}
            if(stack.size>1)OutlinedButton({browse(stack.dropLast(1))},enabled=!busy){Text("Вверх")}
        }
        if(status.isNotEmpty())Text(status)
        page?.let{data->
            Text(stack.last().second)
            Text("Получено ${data.entries.size}, всего объявлено ${data.total}")
            if(data.start+data.entries.size<data.total&&data.entries.isNotEmpty())OutlinedButton({browse(stack,data.start+data.entries.size)},enabled=!busy){Text("Следующая страница")}
            LazyColumn(verticalArrangement=Arrangement.spacedBy(6.dp)){
                items(data.entries,key={it.id}){entry->
                    Text(entry.title,style=MaterialTheme.typography.titleSmall)
                    if(entry.folder)OutlinedButton({browse(stack+(entry.id to entry.title))},enabled=!busy){Text("Открыть папку")}
                    else if(entry.resource!=null){
                    OutlinedButton({
                        if(permit.valid(ep)&&LocalDiscoveryPolicy.endpoint(entry.resource.toString(),ep.host)==entry.resource){
                            runCatching{context.startActivity(Intent(context,PlayerActivity::class.java).putExtra("url",entry.resource.toString()).putExtra("source_url",entry.resource.toString()).putExtra("name",entry.title).putExtra("details","DLNA · системный маршрут"))}.onFailure{status="Не удалось открыть встроенный проигрыватель"}
                        }
                    }){Text("Открыть в «Контуре»")}
                    OutlinedButton({
                        if(permit.valid(ep)&&LocalDiscoveryPolicy.endpoint(entry.resource.toString(),ep.host)==entry.resource){
                            runCatching{context.startActivity(Intent(Intent.ACTION_VIEW,Uri.parse(entry.resource.toString())))}.onFailure{status="Нет подходящего проигрывателя"}
                        }
                    }){Text("Открыть во внешнем проигрывателе")}
                    }else Text("Нет подтверждённого локального адреса медиа")
                }
            }
        }
    }
}
