package ms.contour.scope

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.net.URI

/** Only a recoverable catalogue description. No links, UUIDs, passwords, source URL paths/query or active route IDs. */
object GeneralVpnBackup {
    const val PREFS="routing_backup_recovery"
    const val KEY="catalogue"
    private fun name(value:String,fallback:String):String =
        value.trim().takeIf{it.length in 1..100 && it.none(Char::isISOControl) && !it.contains("://") &&
            !it.contains("token",true)&&!it.contains("password",true)&&
            !Regex("[A-Za-z0-9_-]{32,}").containsMatchIn(it)&&!Regex("[a-fA-F0-9]{8}-[a-fA-F0-9-]{27,}").containsMatchIn(it)}?:fallback
    private fun endpoint(value:String):String=runCatching {
        val u=URI("https://"+value)
        if(u.host.isNullOrBlank()||u.rawUserInfo!=null||u.rawQuery!=null||u.rawFragment!=null||u.rawPath.isNotEmpty())""
        else u.host.take(253)+(if(u.port in 1..65535)":${u.port}" else "")
    }.getOrDefault("")
    private fun protocol(value:String)=value.lowercase().takeIf{it.matches(Regex("[a-z0-9_-]{1,24}"))}.orEmpty()

    @JvmStatic fun export(context:Context):JSONObject {
        val profiles=runCatching{GeneralVpnRepository(context).catalogue()}
        val sources=runCatching{GeneralVpnRepository(context).sources()}
        val p=JSONArray()
        profiles.getOrDefault(emptyList()).forEach{p.put(JSONObject().put("name",name(it.name,"Профиль")).put("type",protocol(it.type)).put("endpoint",endpoint(it.endpoint)))}
        val s=JSONArray()
        sources.getOrDefault(emptyList()).forEach{s.put(JSONObject().put("name",name(it.name,"Подписка")).put("host",endpoint(it.host)).put("count",it.members.size))}
        return validate(JSONObject().put("profiles",p).put("sources",s).put("complete",profiles.isSuccess&&sources.isSuccess))
    }

    @JvmStatic fun validate(raw:JSONObject):JSONObject {
        val profiles=raw.getJSONArray("profiles");val sources=raw.getJSONArray("sources")
        require(profiles.length()<=5000&&sources.length()<=20){"Слишком много метаданных VPN"}
        val ps=JSONArray();val ss=JSONArray()
        for(i in 0 until profiles.length()){val row=profiles.getJSONObject(i)
            ps.put(JSONObject().put("name",name(row.getString("name"),"Профиль")).put("type",protocol(row.optString("type"))).put("endpoint",endpoint(row.optString("endpoint"))))
        }
        for(i in 0 until sources.length()){val row=sources.getJSONObject(i)
            ss.put(JSONObject().put("name",name(row.getString("name"),"Подписка")).put("host",endpoint(row.optString("host"))).put("count",row.optInt("count").coerceIn(0,5000)))
        }
        return JSONObject().put("profiles",ps).put("sources",ss).put("complete",raw.optBoolean("complete"))
    }

    fun recovered(context:Context):JSONObject? = runCatching {
        val raw=context.getSharedPreferences(PREFS,Context.MODE_PRIVATE).getString(KEY,null)?:return null
        validate(JSONObject(raw))
    }.getOrNull()
    fun details(catalogue:JSONObject):String=buildString {
        val profiles=catalogue.getJSONArray("profiles");val sources=catalogue.getJSONArray("sources")
        appendLine("Метаданные, а не доступные для подключения ключи.")
        appendLine("Профили: ${profiles.length()}; подписки: ${sources.length()}. Повторно импортируйте исходные ссылки.")
        for(i in 0 until minOf(profiles.length(),40)){val p=profiles.getJSONObject(i);appendLine("• ${p.optString("name")} · ${p.optString("type")}")}
        if(profiles.length()>40)appendLine("… ещё ${profiles.length()-40}")
        for(i in 0 until sources.length()){ val s=sources.getJSONObject(i);appendLine("• ${s.optString("name")} · ${s.optString("host")} (${s.optInt("count")})") }
        if(!catalogue.optBoolean("complete"))appendLine("Часть защищённых метаданных исходного устройства была недоступна.")
    }
}
