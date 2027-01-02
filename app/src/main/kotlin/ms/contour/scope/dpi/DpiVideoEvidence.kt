package ms.contour.scope.dpi

import android.content.Context
import org.json.JSONObject
import java.net.URI
import java.security.MessageDigest
import kotlin.math.min

/** The player must advance at real wall-clock pace, show a video picture, and
 * receive actual bytes through the candidate's CDN tunnel. Seek/pause/ad samples
 * do not count. No media URLs, cookies or video history are persisted. */
internal class DpiPlaybackMeter {
    data class Sample(val now:Long,val position:Double,val width:Int,val ready:Int,val playing:Boolean,val ad:Boolean,
                      val frames:Long=-1L)
    private var previous:Sample?=null
    private var continuous=0.0
    private var stall=0L
    var playedMs:Long=0;private set
    var longestMs:Long=0;private set
    var longestStallMs:Long=0;private set
    private var samples=0
    fun interrupt() { previous=null;continuous=0.0;stall=0 }
    fun observe(sample:Sample) {
        val old=previous;previous=sample
        if(sample.ad || sample.width<=0 || !sample.position.isFinite() || !sample.playing) {
            continuous=0.0;stall=0;return
        }
        if(old==null || old.ad || !old.playing || old.width<=0)return
        val dt=sample.now-old.now
        if(dt !in 200..2000) { continuous=0.0;stall=0;return }
        val delta=sample.position-old.position
        val framesMoved=sample.frames<0 || old.frames<0 || sample.frames>old.frames
        if(delta>0.07 && delta<=dt/1000.0*1.6+0.2 && sample.ready>=2 && framesMoved) {
            val credited=min(delta,dt/1000.0+0.05)
            continuous+=credited;playedMs+=(credited*1000).toLong();samples++
            longestMs=maxOf(longestMs,(continuous*1000).toLong());stall=0
        } else if(delta<0.07 && delta>=-0.1) {
            stall+=dt;longestStallMs=maxOf(longestStallMs,stall)
            if(stall>=2000)continuous=0.0
        } else { continuous=0.0;stall=0 } // seek or jump never earns played time
    }
    fun confirmed(cdnBytes:Long)=playedMs>=12_000 && samples>=6 && cdnBytes>=128*1024
    fun stable(cdnBytes:Long)=confirmed(cdnBytes) && longestMs>=12_000 && longestStallMs<2500
}

internal object DpiYoutubeLink {
    private val id=Regex("[A-Za-z0-9_-]{11}")
    fun videoId(value:String):String? {
        val uri=runCatching { URI(value.trim()) }.getOrNull()?:return null
        if(!uri.scheme.equals("https",true)||uri.rawUserInfo!=null||uri.port !in listOf(-1,443))return null
        val host=uri.host?.lowercase()?:return null
        val path=uri.path.orEmpty()
        val result=when {
            host=="youtu.be" -> path.removePrefix("/").substringBefore('/')
            host in setOf("youtube.com","www.youtube.com","m.youtube.com") && path=="/watch" ->
                uri.rawQuery?.split('&')?.firstOrNull { it.startsWith("v=") }?.substringAfter("v=")
            host in setOf("youtube.com","www.youtube.com","m.youtube.com") && path.startsWith("/shorts/") -> path.substringAfter("/shorts/").substringBefore('/')
            else -> null
        }
        return result?.takeIf(id::matches)
    }
    fun watch(id:String):String { require(this.id.matches(id));return "https://m.youtube.com/watch?v=$id" }
}

internal data class DpiVideoReceipt(val clips:Int,val stable:Int,val bytes:Long,val playedMs:Long,val at:Long) {
    val valid get()=clips in 0..2 && stable in 0..clips && bytes in 0L..2*DpiVideoTunnel.MAX_BYTES &&
        playedMs in 0L..600_000L && (clips==0 || bytes>=clips*128L*1024 && playedMs>=clips*12_000L)
    val rank get()=if(!valid)0 else if(clips==2 && stable==2)3 else if(clips>0)2 else 0
    fun fresh(now:Long)=valid && now-at in 0L..6*60*60*1000L
}

internal object DpiVideoAwards {
    const val TOP=7
    fun key(network:String, config:String,line:String):String = MessageDigest.getInstance("SHA-256")
        .digest((network+"\u0000"+config+"\u0000"+line).toByteArray()).joinToString("") { "%02x".format(it.toInt() and 255) }

    fun rank(score:StrategyScore, receipt:DpiVideoReceipt?, currentNetworkResult:Boolean):Int =
        when {
            !DpiScoring.recommendable(score) -> 0
            (receipt?.rank ?: 0) >= 2 -> receipt!!.rank
            currentNetworkResult && score.full && score.qualified && score.rounds>=3 -> 1
            else -> 0
        }
    fun top(scores:List<StrategyScore>, receipt:(StrategyScore)->DpiVideoReceipt?, currentNetworkResult:Boolean):List<StrategyScore> =
        scores.filter(DpiScoring::recommendable).sortedWith(compareByDescending<StrategyScore> { rank(it,receipt(it),currentNetworkResult) }
            .thenByDescending { it.full && it.rounds>=3 }.then(DpiScoring.comparator)).take(TOP)

    private const val PREF="dpi_video_receipts"
    fun read(context:Context):Map<String,DpiVideoReceipt> = runCatching {
        val data=JSONObject(context.getSharedPreferences(PREF,Context.MODE_PRIVATE).getString("receipts","{}"))
        data.keys().asSequence().mapNotNull { key ->
            val o=data.optJSONObject(key)?:return@mapNotNull null
            val r=DpiVideoReceipt(o.optInt("clips"),o.optInt("stable"),o.optLong("bytes"),o.optLong("played"),o.optLong("at"))
            if(r.fresh(System.currentTimeMillis()))key to r else null
        }.toMap()
    }.getOrDefault(emptyMap())
    fun save(context:Context,key:String,receipt:DpiVideoReceipt) {
        if(!receipt.valid)return
        val entries=read(context).toMutableMap();entries[key]=receipt
        val json=JSONObject()
        entries.entries.sortedByDescending { it.value.at }.take(30).forEach { (k,r) ->
            json.put(k,JSONObject().put("clips",r.clips).put("stable",r.stable).put("bytes",r.bytes).put("played",r.playedMs).put("at",r.at))
        }
        context.getSharedPreferences(PREF,Context.MODE_PRIVATE).edit().putString("receipts",json.toString()).apply()
    }
}
