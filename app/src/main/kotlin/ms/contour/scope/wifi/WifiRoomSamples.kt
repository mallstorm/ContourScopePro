package ms.contour.scope.wifi

import java.security.MessageDigest
import java.util.UUID

/** A named collection of recent readings of one associated access point, not a distance estimate or heatmap. */
internal object WifiRoomSamples {
    data class Sample(val network:String,val signal:Int,val measuredElapsed:Long)
    data class Measurement(val id:String,val label:String,val network:String,val at:Long,
        val count:Int,val median:Int,val minimum:Int,val maximum:Int)
    fun fingerprint(bssid:String):String? {
        val normalized=bssid.lowercase()
        if(!normalized.matches(Regex("([0-9a-f]{2}:){5}[0-9a-f]{2}"))||
            normalized=="00:00:00:00:00:00"||normalized=="02:00:00:00:00:00")return null
        return MessageDigest.getInstance("SHA-256").digest(normalized.toByteArray(Charsets.UTF_8))
            .joinToString(""){"%02x".format(it.toInt() and 255)}
    }
    fun capture(label:String,current:String,samples:List<Sample>,now:Long,wall:Long):Measurement? {
        val room=label.trim()
        if(room.isEmpty()||room.length>50||room.any(Char::isISOControl)||current.isBlank())return null
        val recent=samples.takeLast(8).filter{it.signal in -126..-1&&now-it.measuredElapsed in 0..12000}
        if(recent.size<3||recent.any{it.network!=current}||now-recent.last().measuredElapsed !in 0..3000)return null
        val readings=recent.map{it.signal}.sorted()
        val middle=readings.size/2
        val median=if(readings.size%2==1)readings[middle] else (readings[middle-1]+readings[middle])/2
        return Measurement(UUID.randomUUID().toString(),room,current,wall,readings.size,median,readings.first(),readings.last())
    }
}
