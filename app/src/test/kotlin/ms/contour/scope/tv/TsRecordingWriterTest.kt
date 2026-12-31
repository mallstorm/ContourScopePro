package ms.contour.scope.tv

import java.io.ByteArrayOutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.URL
import java.util.Base64
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import org.junit.Assert.*
import org.junit.Test

class TsRecordingWriterTest {
    private fun fixture(name:String):ByteArray {
        val text=javaClass.classLoader!!.getResourceAsStream("tv/owned-$name.ts.b64")!!.bufferedReader().use{it.readText()}
        return Base64.getMimeDecoder().decode(text)
    }

    @Test(timeout=15000) fun recordsActualOwnedHttpHlsVodSegmentsAndRejectsTruncatedTransport() {
        val red=fixture("red");val blue=fixture("blue")
        assertTrue(TsRecordingFormat.completeTs(red));assertTrue(TsRecordingFormat.completeTs(blue))
        val partial=red.copyOf(red.size-17)
        val requests=java.util.Collections.synchronizedList(mutableListOf<String>())
        ServerSocket(0,4,InetAddress.getByName("127.0.0.1")).use{server->
            server.soTimeout=6000
            val pool=Executors.newSingleThreadExecutor()
            try {
                val accepted=pool.submit{
                    repeat(4){server.accept().use{peer->
                        peer.soTimeout=4000
                        val reader=peer.getInputStream().bufferedReader()
                        val path=reader.readLine().split(" ")[1];requests+=path
                        while(true){val line=reader.readLine()?:break;if(line.isEmpty())break}
                        val body=when(path){
                            "/vod.m3u8"->"#EXTM3U\r\n#EXT-X-MEDIA-SEQUENCE:1\r\n#EXTINF:1.0,\r\n/red.ts\r\n#EXTINF:1.0,\r\n/blue.ts\r\n#EXT-X-ENDLIST\r\n".toByteArray()
                            "/red.ts"->red
                            "/blue.ts"->blue
                            "/broken.ts"->partial
                            else->error("unexpected path")
                        }
                        peer.getOutputStream().write("HTTP/1.1 200 OK\r\nContent-Length: ${body.size}\r\nConnection: close\r\n\r\n".toByteArray())
                        peer.getOutputStream().write(body);peer.getOutputStream().flush()
                    }}
                }
                val root="http://127.0.0.1:${server.localPort}"
                fun fetch(url:String,limit:Int):TsRecordingWriter.Body {
                    val connection=URL(url).openConnection()
                    connection.connectTimeout=3000;connection.readTimeout=3000
                    val bytes=connection.getInputStream().use{it.readNBytes(limit+1)}
                    check(bytes.size<=limit)
                    return TsRecordingWriter.Body(url,bytes)
                }
                val out=ByteArrayOutputStream()
                var recorded=0
                TsRecordingWriter.hls(fetch("$root/vod.m3u8",20_000),out,{false},::fetch,{error("VOD must not reload")}){recorded+=it}
                assertArrayEquals(red+blue,out.toByteArray());assertEquals(red.size+blue.size,recorded)
                val broken=ByteArrayOutputStream()
                val input=URL("$root/broken.ts").openConnection().apply{connectTimeout=3000;readTimeout=3000}
                input.getInputStream().use{stream->
                    assertThrows(TvRecordingException::class.java){TsRecordingWriter.direct(stream,broken,input.contentLengthLong,{false}){}}
                }
                assertTrue(broken.size()>0)
                assertTrue(TsRecordingFormat.completeTs(broken.toByteArray()))
                assertArrayEquals(partial.copyOf(partial.size-partial.size%188),broken.toByteArray())
                accepted.get(5,TimeUnit.SECONDS)
                assertEquals(listOf("/vod.m3u8","/red.ts","/blue.ts","/broken.ts"),requests)
            }finally{pool.shutdownNow()}
        }
    }

    @Test fun unknownLengthEofIsNotDeclaredACompleteLiveRecording() {
        val data=fixture("red")
        val out=ByteArrayOutputStream()
        assertThrows(TvRecordingException::class.java){TsRecordingWriter.direct(data.inputStream(),out,-1,{false}){}}
        assertArrayEquals(data,out.toByteArray())
        val complete=ByteArrayOutputStream()
        TsRecordingWriter.direct(data.inputStream(),complete,data.size.toLong(),{false}){}
        assertArrayEquals(data,complete.toByteArray())
    }
}
