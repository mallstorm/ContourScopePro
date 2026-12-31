package ms.contour.scope.wifi

import android.content.Context
import android.util.AtomicFile
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** Local bounded room history, only hashed access point identity and readings; no credentials or MAC in exported backups. */
internal object WifiRoomStore {
    private fun file(context:Context)=AtomicFile(File(context.noBackupFilesDir,"wifi_room_measurements.json"))
    @Synchronized fun read(context:Context):List<WifiRoomSamples.Measurement> = runCatching {
        val bytes=file(context).openRead().use{input->
            val out=java.io.ByteArrayOutputStream();val buffer=ByteArray(4096)
            while(true){val n=input.read(buffer);if(n<0)break;if(out.size()+n>128*1024)return emptyList();out.write(buffer,0,n)}
            out.toByteArray()
        }
        if(bytes.size>128*1024)return emptyList()
        val rows=JSONArray(String(bytes,Charsets.UTF_8))
        (0 until minOf(rows.length(),50)).mapNotNull{i->runCatching{
            val row=rows.getJSONObject(i)
            WifiRoomSamples.Measurement(row.getString("id"),row.getString("label"),row.getString("network"),
                row.getLong("at"),row.getInt("count"),row.getInt("median"),row.getInt("min"),row.getInt("max")).also{
                require(it.label.length in 1..50&&it.network.matches(Regex("[0-9a-f]{64}"))&&it.count in 3..8&&
                    it.minimum in -126..-1&&it.maximum in -126..-1&&it.median in it.minimum..it.maximum)
            }
        }.getOrNull() }
    }.getOrDefault(emptyList())
    @Synchronized fun add(context:Context,m:WifiRoomSamples.Measurement):List<WifiRoomSamples.Measurement> {
        val next=(listOf(m)+read(context)).take(50)
        val json=JSONArray().apply{next.forEach{put(JSONObject().put("id",it.id).put("label",it.label)
            .put("network",it.network).put("at",it.at).put("count",it.count).put("median",it.median).put("min",it.minimum).put("max",it.maximum))}}
        val target=file(context);val out=target.startWrite()
        try{out.write(json.toString().toByteArray(Charsets.UTF_8));target.finishWrite(out)}catch(e:Exception){target.failWrite(out);throw e}
        return next
    }
}
