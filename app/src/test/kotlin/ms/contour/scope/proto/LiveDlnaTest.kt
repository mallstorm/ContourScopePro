package ms.contour.scope.proto
import ms.contour.scope.net.LiveFileSocketScope
import ms.contour.scope.net.ScopedLanDiscovery
import org.junit.Assert.*
import org.junit.Test
import android.app.Application
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.net.*
import java.util.concurrent.*

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28,35],application=Application::class)
class LiveDlnaTest{
    private val type="urn:schemas-upnp-org:service:ContentDirectory:1"
    private val loop=InetAddress.getByAddress(byteArrayOf(127,0,0,1))
    private fun scope(port:Int)=LiveFileSocketScope("127.0.0.1",port,loop,false,{true},{it.bind(InetSocketAddress(loop,0))},{})
    private fun soap(host:String)=("<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:BrowseResponse xmlns:u=\"$type\">"+
        "<Result>&lt;DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\"&gt;"+
        "&lt;container id=\"folder\"&gt;&lt;dc:title&gt;Folder&lt;/dc:title&gt;&lt;/container&gt;"+
        "&lt;item id=\"one\"&gt;&lt;dc:title&gt;Owned&lt;/dc:title&gt;&lt;res&gt;http://$host:8200/media&lt;/res&gt;&lt;/item&gt;"+
        "&lt;item id=\"foreign\"&gt;&lt;dc:title&gt;Foreign&lt;/dc:title&gt;&lt;res&gt;http://192.168.9.9/media&lt;/res&gt;&lt;/item&gt;"+
        "&lt;/DIDL-Lite&gt;</Result><NumberReturned>3</NumberReturned><TotalMatches>3</TotalMatches></u:BrowseResponse></s:Body></s:Envelope>").toByteArray()
    @Test fun exactDescriptorAndSafeMedia(){
        val xml=("<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType>"+
            "<serviceList><service><serviceType>$type</serviceType><controlURL>/owned/control</controlURL></service></serviceList></device></root>").toByteArray()
        val desc=ScopedLanDiscovery.parseDescription(xml,false)!!
        assertEquals(type,desc.mediaType);assertEquals("/owned/control",desc.mediaControl)
        val page=LiveDlna.parse(soap("192.168.1.22"),type,"192.168.1.22",false,0)
        assertTrue(page.entries[0].folder);assertEquals("http://192.168.1.22:8200/media",page.entries[1].resource.toString());assertNull(page.entries[2].resource)
        assertNull(LiveDlna.parse(soap("192.168.1.22"),type,"192.168.1.22",true,0).entries[1].resource)
        assertTrue(runCatching{LiveDlna.parse(soap("192.168.1.22").copyOf(90),type,"192.168.1.22",false,0)}.isFailure)
    }
    @Test fun actualExplicitBrowseOnlyAndNoRedirect(){
        for(redirect in listOf(false,true)){
            ServerSocket(0,1,loop).use{server->
                server.soTimeout=4000
                val pool=Executors.newSingleThreadExecutor()
                val receipt=pool.submit<String>{
                    server.accept().use{sock->
                        sock.soTimeout=4000
                        val input=sock.getInputStream();fun line():String{val buf=java.io.ByteArrayOutputStream();while(true){val c=input.read();require(c>=0);if(c==13){require(input.read()==10);return buf.toString("UTF-8")};buf.write(c)}}
                        val request=line();val headers=mutableMapOf<String,String>();while(true){val l=line();if(l.isEmpty())break;headers[l.substringBefore(':').lowercase()]=l.substringAfter(':').trim()}
                        val bytes=ByteArray(headers.getValue("content-length").toInt());java.io.DataInputStream(input).readFully(bytes)
                        assertEquals("POST /owned/control HTTP/1.1",request);assertEquals("\"$type#Browse\"",headers["soapaction"]);assertFalse(headers.containsKey("authorization"))
                        assertTrue(String(bytes).contains("<ObjectID>folder&amp;1</ObjectID>"))
                        val body=soap("127.0.0.1");val output=sock.getOutputStream()
                        if(redirect)output.write("HTTP/1.1 302 Found\r\nLocation: http://192.168.9.9/foreign\r\nContent-Length: 0\r\n\r\n".toByteArray())
                        else{output.write("HTTP/1.1 200 OK\r\nContent-Length: ${body.size}\r\n\r\n".toByteArray());output.write(body)}
                        output.flush();request
                    }
                }
                try{scope(server.localPort).use{lease->
                    val result=runCatching{LiveDlna.read(lease,URI("http://127.0.0.1:${server.localPort}/owned/control"),type,"folder&1",0)}
                    if(redirect)assertTrue(result.isFailure)else assertEquals(3,result.getOrThrow().entries.size)
                    assertEquals("POST /owned/control HTTP/1.1",receipt.get(4,TimeUnit.SECONDS))
                    assertTrue(runCatching{LiveDlna.read(lease,URI("http://192.168.9.9:${server.localPort}/owned/control"),type,"0",0)}.isFailure)
                }}finally{pool.shutdownNow()}
            }
        }
    }
}
