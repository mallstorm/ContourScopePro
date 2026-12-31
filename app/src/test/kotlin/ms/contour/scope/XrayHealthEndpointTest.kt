package ms.contour.scope

import android.app.Application
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.file.Files
import java.security.KeyStore
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import javax.net.ssl.*
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28], application=Application::class)
class XrayHealthEndpointTest {
    @Test fun privateInletPreservesUserRulesAndForcesSelectedExit() {
        val raw = """{"inbounds":[{"tag":"socks","port":10808}],"outbounds":[{"tag":"selected","protocol":"vless"},{"tag":"direct","protocol":"freedom"}],"routing":{"rules":[{"type":"field","domain":["full:example.org"],"outboundTag":"direct"},{"type":"field","inboundTag":["socks"],"ruleTag":"${XrayConfigBuilder.FALLBACK_RULE_TAG}","outboundTag":"selected"}]}}"""
        val endpoint = XrayHealthEndpoint(40123, "fixture-user", "fixture-pass")
        val original = JSONObject(raw)
        val updated = JSONObject(endpoint.attach(raw))
        val inlet = updated.getJSONArray("inbounds").getJSONObject(1)
        assertEquals("127.0.0.1", inlet.getString("listen"))
        assertEquals(40123, inlet.getInt("port"))
        val settings = inlet.getJSONObject("settings")
        assertEquals("password", settings.getString("auth"))
        assertFalse(settings.getBoolean("udp"))
        assertEquals("fixture-user",settings.getJSONArray("accounts").getJSONObject(0).getString("user"))
        val rules = updated.getJSONObject("routing").getJSONArray("rules")
        assertEquals("selected", rules.getJSONObject(0).getString("outboundTag"))
        assertEquals("443", rules.getJSONObject(0).getString("port"))
        assertEquals("tcp", rules.getJSONObject(0).getString("network"))
        assertEquals("full:www.gstatic.com", rules.getJSONObject(0).getJSONArray("domain").getString(0))
        assertEquals(XrayHealthEndpoint.DENY, rules.getJSONObject(1).getString("outboundTag"))
        assertEquals("blackhole", updated.getJSONArray("outbounds").getJSONObject(2).getString("protocol"))
        for (i in 0..1) assertEquals(original.getJSONObject("routing").getJSONArray("rules").getJSONObject(i).toString(),rules.getJSONObject(i+2).toString())
        try { endpoint.attach(updated.toString()); fail("reserved tag collision accepted") } catch (_: IllegalArgumentException) {}
    }

    @Test fun classificationRejectsIncompleteAndNon204Responses() {
        fun response(s:String)=ByteArrayInputStream(s.toByteArray())
        XrayHealthEndpoint.require204(response("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n"))
        for (line in listOf("HTTP/1.1 200 OK\r\n\r\n","HTTP/1.1 204 No Content\r\n","HTTP/1.1 2040 Invalid\r\n\r\n")) {
            try { XrayHealthEndpoint.require204(response(line)); fail("accepted ${line.take(16)}") } catch (_: IOException) {}
        }
    }

    @Test(timeout=45000) fun actualAuthenticatedSocksTlsAndHttpControl() {
        val dir=Files.createTempDirectory("contour-xray-probe-tls").toFile().apply{deleteOnExit()}
        val key=File(dir,"owned.p12").apply{deleteOnExit()}
        val passphrase="fixture-passphrase".toCharArray()
        val process=ProcessBuilder(File(System.getProperty("java.home"),"bin/keytool").path,
            "-genkeypair","-alias","owned","-keyalg","RSA","-keysize","2048","-storetype","PKCS12",
            "-keystore",key.path,"-storepass",String(passphrase),"-keypass",String(passphrase),
            "-dname","CN=localhost","-ext","SAN=dns:localhost","-validity","2").redirectErrorStream(true).start()
        check(process.waitFor(20,TimeUnit.SECONDS)){"keytool timed out"}
        check(process.exitValue()==0){process.inputStream.bufferedReader().readText()}
        val ks=KeyStore.getInstance("PKCS12").apply{key.inputStream().use{load(it,passphrase)}}
        val km=KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm()).apply{init(ks,passphrase)}
        val tm=TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply{init(ks)}
        val serverCtx=SSLContext.getInstance("TLS").apply{init(km.keyManagers,null,null)}
        val clientCtx=SSLContext.getInstance("TLS").apply{init(null,tm.trustManagers,null)}
        val pool=Executors.newSingleThreadExecutor()
        try {
            for ((host,status) in listOf("localhost" to 204,"localhost" to 200,"wrong.invalid" to 204)) {
                ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { listener ->
                    listener.soTimeout=5000
                    val endpoint=XrayHealthEndpoint(listener.localPort,"fixture-user","fixture-pass")
                    val received=pool.submit<Boolean>{
                        listener.accept().use { peer ->
                            peer.soTimeout=5000
                            val input=peer.getInputStream();val output=peer.getOutputStream()
                            assertArrayEquals(byteArrayOf(5,1,2),input.readNBytes(3))
                            output.write(byteArrayOf(5,2));output.flush()
                            assertEquals(1,input.read());assertEquals("fixture-user",String(input.readNBytes(input.read())))
                            assertEquals("fixture-pass",String(input.readNBytes(input.read())))
                            output.write(byteArrayOf(1,0));output.flush()
                            assertArrayEquals(byteArrayOf(5,1,0,3),input.readNBytes(4))
                            assertEquals(host,String(input.readNBytes(input.read())))
                            assertArrayEquals(byteArrayOf(1,187.toByte()),input.readNBytes(2))
                            output.write(byteArrayOf(5,0,0,1,127,0,0,1,0,0));output.flush()
                            try {
                                (serverCtx.socketFactory.createSocket(peer,"localhost",peer.port,true) as SSLSocket).use { tls ->
                                    tls.useClientMode=false;tls.soTimeout=5000;tls.startHandshake()
                                    val reader=BufferedReader(InputStreamReader(tls.inputStream))
                                    assertEquals("GET /generate_204 HTTP/1.1",reader.readLine())
                                    var found=false
                                    while(true){val line=reader.readLine() ?: break;if(line.isEmpty())break;if(line=="Host: $host")found=true}
                                    assertTrue(found)
                                    tls.outputStream.write("HTTP/1.1 $status Fixture\r\nContent-Length: 0\r\n\r\n".toByteArray());tls.outputStream.flush()
                                    true
                                }
                            } catch (e:SSLException) { if(host=="localhost")throw e;false }
                        }
                    }
                    var accepted=false
                    Socket("127.0.0.1",listener.localPort).use{socket->
                        socket.soTimeout=5000;endpoint.socksConnect(socket,host,443)
                        try{XrayHealthEndpoint.verifyHttps(socket,host,443,clientCtx.socketFactory,5000);accepted=true}catch(_:IOException){}
                    }
                    assertEquals(host=="localhost" && status==204,accepted)
                    assertEquals(host=="localhost",received.get(8,TimeUnit.SECONDS))
                }
            }
            ServerSocket(0,1,InetAddress.getByName("127.0.0.1")).use { server ->
                server.soTimeout=5000
                val rejected=pool.submit{
                    server.accept().use{peer->peer.soTimeout=5000;assertArrayEquals(byteArrayOf(5,1,2),peer.getInputStream().readNBytes(3))
                        peer.getOutputStream().write(byteArrayOf(5,0));peer.getOutputStream().flush()}
                }
                Socket("127.0.0.1",server.localPort).use{socket->
                    socket.soTimeout=5000
                    try{XrayHealthEndpoint(server.localPort,"user","pass").socksConnect(socket,"localhost",443);fail("no-auth fallback")}catch(_:IOException){}
                }
                rejected.get(8,TimeUnit.SECONDS)
            }
        } finally { pool.shutdownNow() }
    }
}
