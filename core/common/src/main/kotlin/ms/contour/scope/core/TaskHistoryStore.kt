package ms.contour.scope.core

import android.content.Context
import android.util.AtomicFile
import java.io.File

/** Small private file excluded from Android backup. Serial access is owned by TaskCenter. */
internal class TaskHistoryStore(context:Context) {
    private val file=AtomicFile(File(context.noBackupFilesDir,"task_history_v1.json"))
    fun read():List<TaskCenter.Task> = runCatching {
        file.openRead().use { input ->
            val buffer=ByteArray(8192)
            val out=java.io.ByteArrayOutputStream()
            while(true){ val n=input.read(buffer);if(n<0)break;if(out.size()+n>512*1024)return emptyList();out.write(buffer,0,n) }
            TaskHistoryCodec.decode(out.toString("UTF-8"),System.currentTimeMillis())
        }
    }.getOrDefault(emptyList())
    fun write(items:List<TaskCenter.Task>) {
        val bytes=TaskHistoryCodec.encode(items).toByteArray(Charsets.UTF_8)
        if(bytes.size>512*1024)return
        val output=runCatching{file.startWrite()}.getOrNull()?:return
        try{output.write(bytes);file.finishWrite(output)}catch(_:Exception){file.failWrite(output)}
    }
}
