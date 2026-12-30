package ms.contour.scope.net

import android.app.Application
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.SocketTimeoutException
import java.io.DataInputStream
import java.io.DataOutputStream
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import ms.contour.scope.proto.MqttClient
import ms.contour.scope.proto.RawConsole
import ms.contour.scope.proto.VncClient
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28,35],application=Application::class)
class LiveClientSocketTest{
    private val loop=InetAddress.getByName("127.0.0.1")
    private fun server()=ServerSocket(0,4,loop).apply{soTimeout=3500}
    private fun lease(server:ServerSocket,valid:AtomicBoolean=AtomicBoolean(true))=LiveClientSocket("127.0.0.1",server.localPort,loop,
        {valid.get()},{it.bind(InetSocketAddress(loop,0))},{})
    private fun wait(l:CountDownLatch){assertTrue("owned protocol receipt",l.await(4,TimeUnit.SECONDS))}
    private fun read(input:DataInputStream,count:Int)=ByteArray(count).also{input.readFully(it)}
    @Test fun exactEndpointSingleConnectionAndStickyRevocation(){
        server().use{srv->
            val current=AtomicBoolean(true);val owner=lease(srv,current)
            try{
                try{owner.connect("127.0.0.2",srv.localPort,500);fail("foreign address accepted")}catch(_:java.io.IOException){}
                try{owner.connect("127.0.0.1",1,500);fail("foreign port accepted")}catch(_:java.io.IOException){}
                owner.connect("127.0.0.1",srv.localPort,800).use{
                    srv.accept().use{peer->peer.soTimeout=2000;assertEquals("127.0.0.1",peer.inetAddress.hostAddress)
                        current.set(false);assertFalse(owner.valid());current.set(true);assertFalse(owner.valid());assertEquals(-1,peer.getInputStream().read())}
                }
                try{owner.connect("127.0.0.1",srv.localPort,500);fail("revived lease")}catch(_:java.io.IOException){}
                srv.soTimeout=200;try{srv.accept().close();fail("extra socket")}catch(_:SocketTimeoutException){}
            }finally{owner.close()}
        }
    }
    @Test fun consoleUsesOwnedSocketAndUserWriteOnlyThenStops(){
        server().use{srv->
            val owner=lease(srv);val opened=CountDownLatch(1);val text=CountDownLatch(1);val closed=CountDownLatch(1)
            val client=RawConsole("127.0.0.1",srv.localPort,false,object:RawConsole.Listener{
                override fun onOpen(){opened.countDown()}
                override fun onText(value:String){if(value.contains("owned"))text.countDown()}
                override fun onClosed(error:String?){closed.countDown()}
            },owner)
            try{
                client.connect();srv.accept().use{peer->
                    peer.soTimeout=2000;wait(opened);peer.getOutputStream().write("owned\r\n".toByteArray());wait(text)
                    val input=DataInputStream(peer.getInputStream());peer.soTimeout=200
                    try{input.read();fail("automatic console command")}catch(_:SocketTimeoutException){}
                    peer.soTimeout=2000;client.send("fixture");assertEquals("fixture\r\n",String(read(input,9)))
                    owner.close();client.send("late");assertEquals(-1,input.read());wait(closed)
                }
            }finally{client.close()}
        }
    }
    @Test fun mqttOwnedBrokerNoAutoSubscriptionOrPublish(){
        server().use{srv->
            val owner=lease(srv);val connected=CountDownLatch(1);val closed=CountDownLatch(1)
            val client=MqttClient("127.0.0.1",srv.localPort,false,"owned-client","","",object:MqttClient.Listener{
                override fun onConnected(){connected.countDown()}
                override fun onMessage(topic:String,payload:String){}
                override fun onInfo(text:String){}
                override fun onClosed(error:String?){closed.countDown()}
            },owner)
            try{
                client.connect();srv.accept().use{peer->
                    peer.soTimeout=2000;val input=DataInputStream(peer.getInputStream())
                    assertEquals(0x10,input.readUnsignedByte());val body=read(input,MqttClient.remaining(input));assertTrue(String(body).contains("owned-client"))
                    peer.getOutputStream().write(byteArrayOf(0x20,2,0,0));wait(connected)
                    peer.soTimeout=200;try{input.read();fail("automatic MQTT operation")}catch(_:SocketTimeoutException){}
                    peer.soTimeout=2000;client.publish("owned/topic","hello")
                    assertEquals(0x30,input.readUnsignedByte());val data=DataInputStream(read(input,MqttClient.remaining(input)).inputStream())
                    val topic=String(read(data,data.readUnsignedShort()));assertEquals("owned/topic",topic);assertEquals("hello",String(data.readBytes()))
                    owner.close();try{client.publish("owned/topic","late");fail("stale publish")}catch(_:java.io.IOException){}
                    assertEquals(-1,input.read());wait(closed)
                }
            }finally{client.close()}
        }
    }
    @Test fun mqttTlsDoesNotSendAuthenticationBeforeHandshake(){
        server().use{srv->
            val owner=lease(srv);val connected=AtomicBoolean(false);val closed=CountDownLatch(1)
            val client=MqttClient("127.0.0.1",srv.localPort,true,"owned-tls","fixture-user","fixture-pass",object:MqttClient.Listener{
                override fun onConnected(){connected.set(true)}
                override fun onMessage(topic:String,payload:String){}
                override fun onInfo(text:String){}
                override fun onClosed(error:String?){closed.countDown()}
            },owner)
            try{
                client.connect();srv.accept().use{peer->
                    peer.soTimeout=3500;val input=DataInputStream(peer.getInputStream())
                    assertEquals(0x16,input.readUnsignedByte());read(input,2);val record=read(input,input.readUnsignedShort())
                    assertFalse(String(record).contains("fixture-user"));assertFalse(String(record).contains("fixture-pass"))
                    peer.getOutputStream().write("HTTP/1.0 400 bad\r\n\r\n".toByteArray())
                }
                wait(closed);assertFalse(connected.get());srv.soTimeout=200;try{srv.accept().close();fail("plaintext retry")}catch(_:SocketTimeoutException){}
            }finally{client.close()}
        }
    }
    @Test fun vncOwnedRfbPixelsAndExplicitKeyThenRevoked(){
        server().use{srv->
            val owner=lease(srv);val frame=CountDownLatch(1);val closed=CountDownLatch(1);val pixels=AtomicReference<IntArray>()
            val client=VncClient("127.0.0.1",srv.localPort,"",object:VncClient.Listener{
                override fun onStatus(text:String){}
                override fun onScreen(width:Int,height:Int,name:String){}
                override fun onPixels(x:Int,y:Int,w:Int,h:Int,values:IntArray){pixels.set(values);frame.countDown()}
                override fun onClosed(error:String?){closed.countDown()}
            },owner)
            try{
                Thread(client).start();srv.accept().use{peer->
                    peer.soTimeout=2500;val input=DataInputStream(peer.getInputStream());val out=DataOutputStream(peer.getOutputStream())
                    out.write("RFB 003.008\n".toByteArray());out.flush();assertEquals("RFB 003.008\n",String(read(input,12)))
                    out.write(byteArrayOf(1,1));out.flush();assertEquals(1,input.readUnsignedByte());out.writeInt(0);out.flush();assertEquals(1,input.readUnsignedByte())
                    out.writeShort(2);out.writeShort(1);out.write(ByteArray(16));out.writeInt(5);out.write("owned".toByteArray());out.flush()
                    assertEquals(0,read(input,20)[0].toInt());assertEquals(2,read(input,12)[0].toInt());assertEquals(3,read(input,10)[0].toInt())
                    out.write(byteArrayOf(0,0,0,1));out.writeShort(0);out.writeShort(0);out.writeShort(2);out.writeShort(1);out.writeInt(0)
                    out.write(byteArrayOf(0,0,255.toByte(),0,255.toByte(),0,0,0));out.flush();wait(frame)
                    assertArrayEquals(intArrayOf(0xffff0000.toInt(),0xff0000ff.toInt()),pixels.get());assertEquals(3,read(input,10)[0].toInt())
                    peer.soTimeout=200;try{input.read();fail("automatic VNC key")}catch(_:SocketTimeoutException){}
                    peer.soTimeout=2000;client.press(VncClient.KEY_ENTER);assertEquals(4,read(input,8)[0].toInt());assertEquals(4,read(input,8)[0].toInt())
                    owner.close();client.press(VncClient.KEY_ESC);assertEquals(-1,input.read());wait(closed)
                }
            }finally{client.close()}
        }
    }
}
