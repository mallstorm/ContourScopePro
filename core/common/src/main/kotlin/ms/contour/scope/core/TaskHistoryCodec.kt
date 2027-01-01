package ms.contour.scope.core

import org.json.JSONArray
import org.json.JSONObject
import java.net.URI

/** Private, bounded metadata history. Never serialize callbacks, arbitrary messages, profile links, query strings or credentials. */
object TaskHistoryCodec {
    private val counts=Regex("^(Сайтов|Стратегий|Провайдеров|Ключей|Каналов|Подключений): [0-9]{1,8}$")
    fun ref(value:String):String = value.takeIf { it.matches(Regex("site:[0-9]{1,19}")) }.orEmpty()
    private fun safeTarget(task:TaskCenter.Task):String = when(task.kind) {
        TaskCenter.Kind.SITE_AUDIT,TaskCenter.Kind.CRAWL -> runCatching {
            val uri=URI(if(task.target.contains("://"))task.target else "https://"+task.target)
            uri.host.orEmpty().take(253)
        }.getOrDefault("")
        else -> task.target.takeIf(counts::matches).orEmpty()
    }
    fun encode(items:List<TaskCenter.Task>):String = JSONArray().apply {
        items.filter { it.state != TaskCenter.State.CANCELLED && it.state != TaskCenter.State.CANCELLING }.take(150).forEach { task ->
            put(JSONObject().put("id",task.id).put("kind",task.kind.name).put("target",safeTarget(task))
                .put("state",task.state.name).put("started",task.startedAt).put("finished",task.finishedAt)
                .put("ref",ref(task.resultRef)))
        }
    }.toString()

    fun decode(raw:String, now:Long):List<TaskCenter.Task> {
        if(raw.length>512*1024)return emptyList()
        return runCatching {
            val rows=JSONArray(raw)
            (0 until minOf(rows.length(),150)).mapNotNull { i -> runCatching row@ {
                val row=rows.getJSONObject(i)
                val id=row.getLong("id");check(id>0)
                val kind=TaskCenter.Kind.valueOf(row.getString("kind"))
                val prior=TaskCenter.State.valueOf(row.getString("state"))
                val started=row.getLong("started");check(started>0)
                if(prior==TaskCenter.State.CANCELLED||prior==TaskCenter.State.CANCELLING)return@row null
                val interrupted=prior==TaskCenter.State.RUNNING
                val state=if(interrupted)TaskCenter.State.INTERRUPTED else prior
                val base=TaskCenter.Task(id,kind,kind.title,row.optString("target"),state,
                    progress=if(state==TaskCenter.State.DONE)1f else -1f,
                    detail=if(interrupted)"Приложение завершилось до окончания операции" else "",
                    startedAt=started,finishedAt=if(interrupted)now else row.optLong("finished",0).coerceAtLeast(started),
                    resultRef=ref(row.optString("ref")))
                base.copy(target=safeTarget(base))
            }.getOrNull() }.distinctBy { it.id }
        }.getOrDefault(emptyList())
    }
}
