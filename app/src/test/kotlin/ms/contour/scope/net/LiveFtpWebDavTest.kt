package ms.contour.scope.net

import android.app.Application
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import ms.contour.scope.proto.FtpFs
import ms.contour.scope.proto.WebDavFs
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28,35],application=Application::class)
class LiveFtpWebDavTest{
    val loop=InetAddress.getByName("127.0.0.1")
    private fun server()=ServerSocket(0,4,loop).apply{soTimeout=5000}
    private fun scope(port:Int,ftp:Boolean,current:AtomicBoolean=AtomicBoolean(true))=LiveFileSocketScope("127.0.0.1",port,loop,ftp,
        {current.get()},{it.bind(InetSocketAddress(loop,0))},{})
    private fun line(out:OutputStream,value:String){out.write((value+"\r\n").toByteArray());out.flush()}
    private fun reader(socket:Socket)=BufferedReader(InputStreamReader(socket.getInputStream(),Charsets.UTF_8))
    private fun login(input:BufferedReader,out:OutputStream){
        line(out,"220 owned fixture");assertEquals("USER owned-user",input.readLine());line(out,"331 password")
        assertEquals("PASS owned-pass",input.readLine());line(out,"230 accepted");assertEquals("TYPE I",input.readLine());line(out,"200 binary")
    }
    private fun passive(input:BufferedReader,out:OutputStream,data:ServerSocket,command:String,bytes:ByteArray?,terminal:String="226 complete"){
        assertEquals("EPSV",input.readLine());line(out,"229 Entering Extended Passive Mode (|||${data.localPort}|)")
        data.accept().use{peer->peer.soTimeout=5000;assertEquals("127.0.0.1",peer.inetAddress.hostAddress)
            assertEquals(command,input.readLine());line(out,"150 data")
            if(bytes!=null){peer.getOutputStream().write(bytes);peer.getOutputStream().flush()}
            else assertEquals("owned upload",String(peer.getInputStream().readBytes()))
        }
        line(out,terminal)
    }
    @Test(timeout=30000) fun actualFtpListDownloadUploadAndExactCompletion(){
        server().use{control->server().use{data->
            val pool=Executors.newSingleThreadExecutor()
            val future=pool.submit{
                control.accept().use{peer->peer.soTimeout=5000;val i=reader(peer);val o=peer.getOutputStream();login(i,o)
                    assertEquals("PWD",i.readLine());line(o,"257 \"/\"")
                    passive(i,o,data,"MLSD /","type=file;size=10; owned.txt\r\n".toByteArray())
                    passive(i,o,data,"RETR /owned.txt","owned file".toByteArray())
                    passive(i,o,data,"STOR /upload.txt",null)
                    passive(i,o,data,"RETR /broken.txt","partial".toByteArray(),"426 transfer failed")
                    assertNull(i.readLine())
                }
            }
            val live=scope(control.localPort,true);val ftp=FtpFs("127.0.0.1",control.localPort,false,"owned-user","owned-pass",live)
            try{
                ftp.connect();assertEquals("/",ftp.home());assertEquals("owned.txt",ftp.list("/").single().name)
                val bytes=ByteArrayOutputStream();ftp.download("/owned.txt",bytes);assertEquals("owned file",bytes.toString("UTF-8"))
                ftp.upload("/upload.txt",ByteArrayInputStream("owned upload".toByteArray()))
                try{ftp.download("/broken.txt",ByteArrayOutputStream());fail("false completion")}catch(_:java.io.IOException){}
                assertFalse(live.valid());future.get(10,TimeUnit.SECONDS)
            }finally{ftp.close();pool.shutdownNow()}
        }}
    }
    @Test(timeout=30000) fun foreignPasvDoesNotOpenAnyDataConnection(){
        server().use{control->server().use{data->
            val pool=Executors.newSingleThreadExecutor()
            val future=pool.submit{
                control.accept().use{peer->peer.soTimeout=5000;val i=reader(peer);val o=peer.getOutputStream();login(i,o)
                    assertEquals("EPSV",i.readLine());line(o,"502 unsupported");assertEquals("PASV",i.readLine())
                    line(o,"227 Entering Passive Mode (127,0,0,2,${data.localPort/256},${data.localPort%256})")
                    assertNull(i.readLine())
                }
            }
            val live=scope(control.localPort,true);val ftp=FtpFs("127.0.0.1",control.localPort,false,"owned-user","owned-pass",live)
            try{ftp.connect();try{ftp.list("/");fail("foreign passive address")}catch(_:java.io.IOException){}
                assertFalse(live.valid());future.get(10,TimeUnit.SECONDS);data.soTimeout=250
                try{data.accept().close();fail("foreign passive data contact")}catch(_:SocketTimeoutException){}
            }finally{ftp.close();pool.shutdownNow()}
        }}
    }
    private fun http(peer:Socket,expected:String,status:String,body:String){
        peer.soTimeout=5000;val i=reader(peer);assertEquals(expected,i.readLine());var auth=false;var length=0
        while(true){val h=i.readLine()?:error("headers ended");if(h.isEmpty())break;if(h.startsWith("Authorization: Basic "))auth=true
            if(h.startsWith("Content-Length:"))length=h.substringAfter(':').trim().toInt()}
        assertTrue(auth);repeat(length){assertTrue(i.read()>=0)}
        val bytes=body.toByteArray();val o=peer.getOutputStream()
        o.write(("HTTP/1.1 $status\r\nContent-Length: ${bytes.size}\r\nConnection: close\r\n\r\n").toByteArray());o.write(bytes);o.flush()
    }
    private fun listing(href:String)="""<d:multistatus xmlns:d="DAV:"><d:response><d:href>$href</d:href><d:propstat><d:prop><d:displayname>owned</d:displayname><d:getcontentlength>10</d:getcontentlength><d:resourcetype/></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response></d:multistatus>"""
    @Test(timeout=30000) fun webDavActualSameHostPathAndForeignHrefRejected(){
        server().use{srv->
            val pool=Executors.newSingleThreadExecutor()
            val future=pool.submit{
                srv.accept().use{http(it,"PROPFIND /base HTTP/1.1","207 Multi-Status",listing("/base/owned.txt"))}
                srv.accept().use{http(it,"GET /base/owned.txt HTTP/1.1","200 OK","owned file")}
                srv.accept().use{http(it,"PROPFIND /base HTTP/1.1","207 Multi-Status",listing("http://127.0.0.2:${srv.localPort}/base/other"))}
            }
            val live=scope(srv.localPort,false);val dav=WebDavFs("127.0.0.1",srv.localPort,false,"owned-user","owned-pass","/base",live)
            try{
                val item=dav.list("/base").single();assertEquals("/base/owned.txt",item.path)
                val bytes=ByteArrayOutputStream();dav.download(item.path,bytes);assertEquals("owned file",bytes.toString("UTF-8"))
                try{dav.list("/base");fail("foreign href accepted")}catch(_:java.io.IOException){}
                future.get(10,TimeUnit.SECONDS)
                try{dav.download("/base/../outside",ByteArrayOutputStream());fail("traversal accepted")}catch(_:IllegalArgumentException){}
                srv.soTimeout=250;try{srv.accept().close();fail("traversal network contact")}catch(_:SocketTimeoutException){}
            }finally{dav.close();pool.shutdownNow()}
        }
    }
    @Test fun exactPassiveReceiptAndWebDavTraversalPolicy(){
        val epsv=LivePassiveEndpoint.fromReply("127.0.0.1",229,"229 Passive (|||34567|)")!!
        assertEquals(34567,epsv.consume("127.0.0.1"));assertNull(epsv.consume("127.0.0.1"))
        assertNull(LivePassiveEndpoint.fromReply("127.0.0.1",227,"227 Passive (127,0,0,2,135,7)"))
        assertNull(LivePassiveEndpoint.fromReply("127.0.0.1",229,"229 Passive (|||80|)"))
        assertNull(LivePassiveEndpoint.fromReply("127.0.0.1",229,"229 Passive (|||65536|)"))
        val dav=ms.contour.scope.proto.LiveWebDavListing
        assertEquals("/base/safe name",dav.href("/base/safe%20name","127.0.0.1",80,false,"/base","/base"))
        for(bad in listOf("/base/../outside","/base/%2e%2e/outside","/base/%252e%252e","/base/child%2Fother","//127.0.0.2/base/file","http://127.0.0.1:8080/base/file","https://127.0.0.1/base/file","/base/child/other","/base/file?token=x"))
            assertNull(bad,dav.href(bad,"127.0.0.1",80,false,"/base","/base"))
    }
}
