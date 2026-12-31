package ms.contour.scope.site

import android.content.Context
import android.util.AtomicFile
import ms.contour.scope.SearchMetricsEngine
import ms.contour.scope.core.TaskHistoryCodec
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** Private report snapshots, never re-run a network audit when an old task is opened. */
internal object SiteReportArchive {
    data class Snapshot(val report:Report,val full:Boolean,val speed:SearchMetricsEngine.PageSpeed?=null,val speedAt:Long=0L)
    private const val SIZE=1024*1024
    private fun root(context:Context)=File(context.noBackupFilesDir,"site_task_reports").apply{mkdirs()}
    private fun file(context:Context,ref:String):File? {
        val validated=TaskHistoryCodec.ref(ref)
        return if(validated.isEmpty())null else File(root(context),validated.substringAfter(':')+".json")
    }

    @Synchronized fun save(context:Context,ref:String,snapshot:Snapshot):Boolean {
        val target=file(context,ref)?:return false
        val data=runCatching{encode(snapshot).toString().toByteArray(Charsets.UTF_8)}.getOrNull()?:return false
        if(data.size>SIZE)return false
        val atomic=AtomicFile(target)
        val out=runCatching{atomic.startWrite()}.getOrNull()?:return false
        try{out.write(data);atomic.finishWrite(out)}catch(_:Exception){atomic.failWrite(out);return false}
        root(context).listFiles()?.filter{it.name.matches(Regex("[0-9]{1,19}\\.json"))}
            ?.sortedByDescending{it.lastModified()}?.drop(100)?.forEach{AtomicFile(it).delete()}
        return true
    }
    @Synchronized fun load(context:Context,ref:String):Snapshot?=runCatching{
        val target=file(context,ref)?:return null
        AtomicFile(target).openRead().use{ input ->
            val out=java.io.ByteArrayOutputStream();val bytes=ByteArray(8192)
            while(true){val count=input.read(bytes);if(count<0)break;if(out.size()+count>SIZE)return null;out.write(bytes,0,count)}
            decode(JSONObject(out.toString("UTF-8")))
        }
    }.getOrNull()
    @Synchronized fun updateSpeed(context:Context,ref:String,timestamp:Long,speed:SearchMetricsEngine.PageSpeed,measuredAt:Long) {
        val old=load(context,ref)?:return
        if(old.report.timestamp!=timestamp||old.speedAt>measuredAt)return
        save(context,ref,old.copy(speed=speed,speedAt=measuredAt))
    }
    private fun encode(snapshot:Snapshot):JSONObject {
        val r=snapshot.report
        val sections=JSONArray()
        r.sections.forEach{ s ->
            val checks=JSONArray()
            s.checks.forEach{c->checks.put(JSONObject().put("title",c.title).put("level",c.level.name).put("text",c.text).put("fix",c.fix).put("tech",c.tech))}
            sections.put(JSONObject().put("key",s.key).put("title",s.title).put("weight",s.weight).put("checks",checks))
        }
        val facts=JSONArray();r.facts.forEach{facts.put(JSONArray().put(it.first).put(it.second))}
        val i=r.info
        val info=JSONObject().put("response",i.responseMs).put("sslText",i.sslText).put("sslOk",i.sslOk?:JSONObject.NULL)
            .put("indexable",i.indexable?:JSONObject.NULL).put("viewport",i.viewport).put("cms",i.cms).put("server",i.server).put("cdn",i.cdn).put("dns",i.dns)
        val json=JSONObject().put("target",r.target).put("host",r.host).put("timestamp",r.timestamp).put("reachable",r.reachable)
            .put("sections",sections).put("facts",facts).put("previous",r.previousScore?:JSONObject.NULL).put("info",info)
            .put("full",snapshot.full).put("speedAt",snapshot.speedAt)
        snapshot.speed?.let{s->
            val p=JSONObject().put("requested",s.requested).put("available",s.available).put("strategy",s.strategy)
                .put("performance",s.performance).put("accessibility",s.accessibility).put("bestPractices",s.bestPractices).put("seo",s.seo)
                .put("lcp",s.lcpMs.takeIf(Double::isFinite)?: -1.0).put("inp",s.inpMs.takeIf(Double::isFinite)?: -1.0)
                .put("cls",s.cls.takeIf(Double::isFinite)?: -1.0).put("fcp",s.fcpMs.takeIf(Double::isFinite)?: -1.0)
                .put("ttfb",s.ttfbMs.takeIf(Double::isFinite)?: -1.0).put("tbt",s.tbtMs.takeIf(Double::isFinite)?: -1.0)
                .put("field",s.fieldAssessment).put("error",if(s.error.isBlank())"" else "Метрики не получены")
            json.put("speed",p)
        }
        return json
    }
    private fun decode(json:JSONObject):Snapshot {
        val sections=json.getJSONArray("sections").let{a->(0 until a.length()).map{n->
            val s=a.getJSONObject(n)
            val checks=s.getJSONArray("checks").let{c->(0 until c.length()).map{i->c.getJSONObject(i).let{
                Check(it.getString("title"),Level.valueOf(it.getString("level")),it.getString("text"),it.optString("fix"),it.optString("tech"))
            }}}
            Section(s.getString("key"),s.getString("title"),checks,s.getInt("weight"))
        }}
        val facts=json.getJSONArray("facts").let{a->(0 until a.length()).map{n->a.getJSONArray(n).let{it.getString(0) to it.getString(1)}}}
        val i=json.getJSONObject("info")
        fun tri(key:String)=if(i.isNull(key))null else i.getBoolean(key)
        val info=SiteInfo(i.getLong("response"),i.getString("sslText"),tri("sslOk"),tri("indexable"),i.getBoolean("viewport"),
            i.optString("cms"),i.optString("server"),i.optString("cdn"),i.optString("dns"))
        val r=Report(json.getString("target"),json.getString("host"),json.getLong("timestamp"),json.getBoolean("reachable"),sections,facts,
            if(json.isNull("previous"))null else json.getInt("previous"),info)
        val speed=json.optJSONObject("speed")?.let{p->SearchMetricsEngine.PageSpeed().apply {
            requested=p.getBoolean("requested");available=p.getBoolean("available");strategy=p.optString("strategy")
            performance=p.optInt("performance",-1);accessibility=p.optInt("accessibility",-1);bestPractices=p.optInt("bestPractices",-1);seo=p.optInt("seo",-1)
            lcpMs=p.optDouble("lcp",-1.0);inpMs=p.optDouble("inp",-1.0);cls=p.optDouble("cls",-1.0);fcpMs=p.optDouble("fcp",-1.0);ttfbMs=p.optDouble("ttfb",-1.0);tbtMs=p.optDouble("tbt",-1.0)
            fieldAssessment=p.optString("field","NO_DATA");error=p.optString("error")
        }}
        return Snapshot(r,json.getBoolean("full"),speed,json.optLong("speedAt",0L))
    }
}
