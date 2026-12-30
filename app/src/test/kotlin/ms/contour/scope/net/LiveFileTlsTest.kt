package ms.contour.scope.net

import android.app.Application
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.nio.file.Files
import java.security.KeyStore
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import javax.net.ssl.*
import ms.contour.scope.proto.FtpFs
import ms.contour.scope.proto.WebDavFs
import org.junit.Assert.*
import org.junit.BeforeClass
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class LiveFileTlsTest{
    private val loop=InetAddress.getByName("127.0.0.1")
    private fun scope(port:Int,ftp:Boolean)=LiveFileSocketScope("127.0.0.1",port,loop,ftp,{true},{it.bind(InetSocketAddress(loop,0))},{})
    private fun contexts(match:Boolean):Pair<SSLContext,SSLContext>{
        val keys=KeyStore.getInstance("PKCS12").apply{(if(match)ipKey else wrongKey).inputStream().use{load(it,password)}}
        val km=KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm()).apply{init(keys,password)}
        val tm=TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply{init(keys)}
        return SSLContext.getInstance("TLS").apply{init(km.keyManagers,null,null)} to SSLContext.getInstance("TLS").apply{init(null,tm.trustManagers,null)}
    }
    private fun line(out:OutputStream,value:String){out.write((value+"\r\n").toByteArray());out.flush()}
    private fun reader(socket:Socket)=BufferedReader(InputStreamReader(socket.getInputStream(),Charsets.UTF_8))
    private fun wrap(ctx:SSLContext,raw:Socket):SSLSocket=(ctx.socketFactory.createSocket(raw,"127.0.0.1",raw.port,true) as SSLSocket).apply{useClientMode=false;soTimeout=5000;startHandshake()}
    @Test(timeout=30000) fun actualWebDavTlsIdentityBeforeCredentials(){
        for(match in listOf(false,true)){
            val (serverCtx,clientCtx)=contexts(match);val previous=SSLContext.getDefault();val auth=AtomicBoolean(false)
            val server=serverCtx.serverSocketFactory.createServerSocket(0,1,loop) as SSLServerSocket
            val pool=Executors.newSingleThreadExecutor()
            val received=pool.submit{
                try{(server.accept() as SSLSocket).use{peer->peer.soTimeout=5000;peer.startHandshake()
                    val i=reader(peer);assertEquals("GET /owned HTTP/1.1",i.readLine())
                    while(true){val h=i.readLine()?:break;if(h.isEmpty())break;if(h.startsWith("Authorization:"))auth.set(true)}
                    peer.outputStream.write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok".toByteArray());peer.outputStream.flush()
                }}catch(e:SSLException){if(match)throw e}
            }
            val live=scope(server.localPort,false);val dav=WebDavFs("127.0.0.1",server.localPort,true,"owned-user","owned-pass","/",live)
            try{
                SSLContext.setDefault(clientCtx);val bytes=ByteArrayOutputStream();var accepted=true
                try{dav.download("/owned",bytes)}catch(_:SSLException){accepted=false}
                received.get(10,TimeUnit.SECONDS)
                assertEquals(match,accepted);assertEquals(match,auth.get());assertEquals(if(match)"ok" else "",bytes.toString("UTF-8"))
            }finally{dav.close();server.close();pool.shutdownNow();SSLContext.setDefault(previous)}
        }
    }
    @Test(timeout=30000) fun actualExplicitFtpsControlAndProtectedPassiveDataAfterPreliminaryReply(){
        val (serverCtx,clientCtx)=contexts(true);val previous=SSLContext.getDefault()
        ServerSocket(0,2,loop).use{control->ServerSocket(0,1,loop).use{data->
            control.soTimeout=5000;data.soTimeout=5000
            val pool=Executors.newSingleThreadExecutor()
            val received=pool.submit{
                control.accept().use{raw->raw.soTimeout=5000;val i=reader(raw);line(raw.getOutputStream(),"220 owned")
                    assertEquals("AUTH TLS",i.readLine());line(raw.getOutputStream(),"234 upgrade")
                    wrap(serverCtx,raw).use{peer->
                        val input=reader(peer);val out=peer.getOutputStream()
                        assertEquals("USER owned-user",input.readLine());line(out,"331 pass");assertEquals("PASS owned-pass",input.readLine());line(out,"230 accepted")
                        assertEquals("TYPE I",input.readLine());line(out,"200 binary");assertEquals("PBSZ 0",input.readLine());line(out,"200 okay")
                        assertEquals("PROT P",input.readLine());line(out,"200 protected");assertEquals("EPSV",input.readLine())
                        line(out,"229 Passive (|||${data.localPort}|)")
                        data.accept().use{plainData->plainData.soTimeout=5000;assertEquals("RETR /owned",input.readLine());line(out,"150 data")
                            wrap(serverCtx,plainData).use{protected->protected.outputStream.write("secure bytes".toByteArray());protected.outputStream.flush()}
                        }
                        line(out,"226 complete")
                    }
                }
            }
            val live=scope(control.localPort,true);val ftp=FtpFs("127.0.0.1",control.localPort,true,"owned-user","owned-pass",live,false)
            try{SSLContext.setDefault(clientCtx);ftp.connect();val bytes=ByteArrayOutputStream();ftp.download("/owned",bytes);assertEquals("secure bytes",bytes.toString("UTF-8"));received.get(10,TimeUnit.SECONDS)}
            finally{ftp.close();pool.shutdownNow();SSLContext.setDefault(previous)}
        }}
    }
    @Test(timeout=30000) fun explicitFtpsWrongIdentityNeverSendsLoginOrRetriesPlaintext(){
        val (serverCtx,clientCtx)=contexts(false);val previous=SSLContext.getDefault();val auth=AtomicBoolean(false)
        ServerSocket(0,2,loop).use{control->
            control.soTimeout=5000;val pool=Executors.newSingleThreadExecutor()
            val received=pool.submit{
                control.accept().use{raw->raw.soTimeout=5000;line(raw.getOutputStream(),"220 owned")
                    assertEquals("AUTH TLS",reader(raw).readLine());line(raw.getOutputStream(),"234 upgrade")
                    try{wrap(serverCtx,raw).use{peer->if(reader(peer).readLine()?.startsWith("USER")==true)auth.set(true)}}catch(_:SSLException){}
                }
            }
            val live=scope(control.localPort,true);val ftp=FtpFs("127.0.0.1",control.localPort,true,"owned-user","owned-pass",live,false)
            try{
                SSLContext.setDefault(clientCtx)
                try{ftp.connect();fail("untrusted identity accepted")}catch(_:SSLException){}
                received.get(10,TimeUnit.SECONDS);assertFalse(auth.get());assertFalse(live.valid())
                control.soTimeout=250;try{control.accept().close();fail("plaintext retry")}catch(_:SocketTimeoutException){}
            }finally{ftp.close();pool.shutdownNow();SSLContext.setDefault(previous)}
        }
    }
    companion object{
        private val password="fixture-passphrase".toCharArray()
        private lateinit var ipKey:File
        private lateinit var wrongKey:File
        @JvmStatic @BeforeClass fun createCertificates(){
            val dir=Files.createTempDirectory("contour-live-file-tls").toFile().apply{deleteOnExit()}
            fun key(name:String,san:String):File{
                val file=File(dir,name).apply{deleteOnExit()}
                val process=ProcessBuilder(File(System.getProperty("java.home"),"bin/keytool").path,
                    "-genkeypair","-alias","owned","-keyalg","RSA","-keysize","2048","-storetype","PKCS12",
                    "-keystore",file.path,"-storepass",String(password),"-keypass",String(password),"-dname","CN=localhost","-ext","SAN=$san","-validity","2").redirectErrorStream(true).start()
                check(process.waitFor(30,TimeUnit.SECONDS)){"keytool timed out"};check(process.exitValue()==0){process.inputStream.bufferedReader().readText()};return file
            }
            ipKey=key("ip.p12","ip:127.0.0.1");wrongKey=key("wrong.p12","dns:localhost")
        }
    }
}
