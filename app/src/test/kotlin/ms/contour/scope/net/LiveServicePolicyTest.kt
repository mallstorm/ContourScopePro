package ms.contour.scope.net

import android.app.Application
import ms.contour.scope.Models
import ms.contour.scope.ScannerEngine
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.function.BooleanSupplier
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28,35],application=Application::class)
class LiveServicePolicyTest {
    private val host="192.168.188.22"
    @Test fun announcementsAreNotConnectionProofAndUnsafeLocationsDoNotOpen(){
        val d=Models.DiscoveredDevice().apply{ip=host;protocol="ONVIF WS-Discovery";location="http://$host:8080/onvif/device_service"}
        val valid=LiveServicePolicy.discovered(d,host)!!
        assertEquals(LiveEvidence.ANNOUNCED,valid.evidence);assertEquals(8080,valid.port)
        assertEquals(d.location,valid.uri)
        for(bad in listOf("http://192.168.188.23/onvif","http://user@$host/onvif","http://$host/onvif?a=b",
            "http://$host/onvif http://192.168.188.23/onvif","http://$host/../onvif")){
            d.location=bad;assertNull(LiveServicePolicy.discovered(d,host))
        }
        d.protocol="SSDP/UPnP";d.location="http://$host/device.xml";assertNull(LiveServicePolicy.discovered(d,host))
        d.protocol="mDNS/DNS-SD";d.services="_rdp._tcp.local. · name";d.port=3390
        assertEquals("rdp://$host:3390",LiveServicePolicy.discovered(d,host)?.uri)
        d.services="_rtsp._tcp.local";d.port=554;assertNull(LiveServicePolicy.discovered(d,host)?.uri)
        d.services="_ipp._tcp.local";d.port=631;assertEquals("IPP",LiveServicePolicy.discovered(d,host)?.protocol);assertNull(LiveServicePolicy.discovered(d,host)?.uri)
    }
    @Test fun tcpPortDoesNotEstablishProtocol(){
        val r=Models.PortResult().apply{ip=host;port=3389;open=true;service="RDP";confidence="low"}
        assertEquals(LiveEvidence.TCP_ONLY,LiveServicePolicy.scanned(r,host)?.evidence)
        assertNull(LiveServicePolicy.scanned(r,host)?.uri)
        r.confidence="high";assertEquals("rdp://$host:3389",LiveServicePolicy.scanned(r,host)?.uri)
        r.port=443;r.service="TCP";assertEquals(LiveEvidence.TCP_ONLY,LiveServicePolicy.scanned(r,host,"https://192.168.188.23/")?.evidence)
        assertEquals(LiveEvidence.CONFIRMED,LiveServicePolicy.scanned(r,host,"https://$host/")?.evidence)
        r.open=false;assertNull(LiveServicePolicy.scanned(r,host))
    }
    @Test fun actualOwnedSocketAndStickyOwnerBeforeContact(){
        ServerSocket(0,4,InetAddress.getByName("127.0.0.1")).use{server->
            val done=CountDownLatch(1);val result=mutableListOf<Models.PortResult>()
            val config=ScannerEngine.Config().apply{localSource=InetAddress.getByName("127.0.0.1");exactOwner=BooleanSupplier{true};tcpOnly=true;timeoutMs=500;concurrency=2}
            ScannerEngine.start(listOf("127.0.0.1"),listOf(server.localPort),config,object:ScannerEngine.Listener{
                override fun onStarted(hosts:Int,ports:Int,total:Int){}
                override fun onProgress(completed:Int,total:Int,openCount:Int,currentTarget:String?){}
                override fun onOpen(item:Models.PortResult?){}
                override fun onComplete(items:MutableList<Models.PortResult>?,cancelled:Boolean,durationMs:Long,error:String?){result.addAll(items.orEmpty());done.countDown()}
            })
            server.soTimeout=2000;server.accept().use{assertEquals("127.0.0.1",it.inetAddress.hostAddress)}
            assertTrue(done.await(3,TimeUnit.SECONDS));assertEquals("TCP",result.single().service)
            val cancelled=CountDownLatch(1);val stop=AtomicBoolean(false)
            config.exactOwner=BooleanSupplier{false}
            ScannerEngine.start(listOf("127.0.0.1"),listOf(server.localPort),config,object:ScannerEngine.Listener{
                override fun onStarted(hosts:Int,ports:Int,total:Int){}
                override fun onProgress(completed:Int,total:Int,openCount:Int,currentTarget:String?){}
                override fun onOpen(item:Models.PortResult?){}
                override fun onComplete(items:MutableList<Models.PortResult>?,wasCancelled:Boolean,durationMs:Long,error:String?){stop.set(wasCancelled&&items.orEmpty().isEmpty());cancelled.countDown()}
            })
            assertTrue(cancelled.await(3,TimeUnit.SECONDS));assertTrue(stop.get())
            server.soTimeout=250;try{server.accept().close();fail("Revoked owner made contact")}catch(expected:java.net.SocketTimeoutException){}
        }
    }
}
