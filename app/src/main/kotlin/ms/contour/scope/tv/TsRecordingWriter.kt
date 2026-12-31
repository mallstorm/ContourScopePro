package ms.contour.scope.tv

import java.io.InputStream
import java.io.OutputStream
import java.net.URL

/** Actual recorder transport core; only aligned, validated MPEG-TS packets/segments reach the file. */
internal object TsRecordingWriter {
    data class Body(val url:String,val bytes:ByteArray)

    fun direct(input:InputStream,out:OutputStream,expectedBytes:Long,done:()->Boolean,onBytes:(Int)->Unit) {
        val packet=TsRecordingFormat.PACKET
        val buffer=ByteArray(packet*176)
        var remainder=0;var written=0L
        while(!done()){
            val n=input.read(buffer,remainder,buffer.size-remainder)
            if(n<0){
                if(remainder>0)throw TvRecordingException("Поток оборвался посреди MPEG-TS пакета")
                if(expectedBytes<0)throw TvRecordingException("Поток неизвестной длины завершился без явной остановки")
                if(written!=expectedBytes)throw TvRecordingException("Источник завершил поток раньше ожидаемого размера")
                return
            }
            if(done())return
            val buffered=remainder+n;val aligned=buffered-buffered%packet
            if(aligned>0){
                if(!TsRecordingFormat.completeTs(buffer,aligned))throw TvRecordingException("Повреждённый MPEG-TS поток")
                out.write(buffer,0,aligned);written+=aligned;onBytes(aligned)
            }
            remainder=buffered-aligned
            if(remainder>0)buffer.copyInto(buffer,0,aligned,buffered)
        }
    }

    fun hls(first:Body,out:OutputStream,done:()->Boolean,fetch:(String,Int)->Body,
            wait:()->Unit,onBytes:(Int)->Unit) {
        var current=first
        var text=String(current.bytes,Charsets.UTF_8)
        TsRecordingFormat.checkMaster(text)
        val variants=StreamChecker.parseMaster(text,current.url)
        if(variants.isNotEmpty()){
            val selected=variants.maxByOrNull{it.bandwidth}?:return
            current=fetch(selected.url,2_000_000);text=String(current.bytes,Charsets.UTF_8)
        }
        val reloadUrl=current.url
        var next:Long?=null;var emptyPolls=0
        while(!done()){
            val playlist=TsRecordingFormat.media(text)
            val from=TsRecordingFormat.firstUnrecorded(playlist,next)
            if(from>=playlist.segments.size){
                if(++emptyPolls>=20&&!playlist.ended)throw TvRecordingException("Прямой эфир перестал обновляться")
            }else emptyPolls=0
            for(i in from until playlist.segments.size){
                if(done())return
                val segment=fetch(URL(URL(current.url),playlist.segments[i]).toString(),32_000_000).bytes
                if(done())return
                if(!TsRecordingFormat.completeTs(segment))throw TvRecordingException("HLS-сегмент не является полным MPEG-TS")
                out.write(segment);onBytes(segment.size)
                next=playlist.sequence+i+1
            }
            if(playlist.ended||done())return
            wait()
            if(done())return
            current=fetch(reloadUrl,2_000_000);text=String(current.bytes,Charsets.UTF_8)
        }
    }
}
