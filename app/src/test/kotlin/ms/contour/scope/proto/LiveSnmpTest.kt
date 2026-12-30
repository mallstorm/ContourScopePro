package ms.contour.scope.proto
import ms.contour.scope.net.LiveUdpScope
import org.junit.Assert.*
import org.junit.Test
import java.net.*
import java.util.concurrent.*
import java.util.concurrent.atomic.AtomicBoolean

class LiveSnmpTest {
    private val loop=InetAddress.getByAddress(byteArrayOf(127,0,0,1))
    private fun tlv(tag:Int,vararg payload:ByteArray):ByteArray {
        val x=payload.fold(byteArrayOf()){a,b->a+b};require(x.size<128);return byteArrayOf(tag.toByte(),x.size.toByte())+x
    }
    private fun int(n:Int)=tlv(2,byteArrayOf((n shr 8).toByte(),n.toByte()))
    private fun reply(id:Int,word:String="owned",last:Int=0,branch:Int=1)=tlv(48,tlv(2,byteArrayOf(1)),tlv(4,word.toByteArray()),
        tlv(162,int(id),tlv(2,byteArrayOf(0)),tlv(2,byteArrayOf(0)),tlv(48,tlv(48,tlv(6,byteArrayOf(43,6,1,2,1,1,branch.toByte(),last.toByte())),tlv(4,"owned device".toByteArray())))))
    private fun requestId(packet:DatagramPacket):Int {
        val d=packet.data;val n=d[6].toInt() and 255;val p=7+n
        require((d[p].toInt() and 255) in listOf(160,161))
        val size=d[p+3].toInt() and 255;var id=0;repeat(size){id=(id shl 8) or (d[p+4+it].toInt() and 255)};return id
    }
    private fun scope(port:Int,current:()->Boolean={true})=LiveUdpScope("127.0.0.1",port,loop,current,{it.bind(InetSocketAddress(loop,0))},{})
    @Test fun exactOwnedGetAndWalk() {
        DatagramSocket(0,loop).use{server->
            server.soTimeout=4000
            val executor=Executors.newSingleThreadExecutor()
            val received=executor.submit<Int>{
                repeat(4){i->
                    val p=DatagramPacket(ByteArray(1024),1024);server.receive(p);val id=requestId(p)
                    val value=reply(id,last=if(i==2)1 else 0,branch=if(i==3)2 else 1)
                    server.send(DatagramPacket(value,value.size,p.address,p.port))
                };4
            }
            try{
                scope(server.localPort).use{val result=LiveSnmp.read(it,"127.0.0.1",server.localPort,"owned","1.3.6.1.2.1.1.1.0",false);assertEquals("owned device",result.rows.single().value)}
                scope(server.localPort).use{val result=LiveSnmp.read(it,"127.0.0.1",server.localPort,"owned","1.3.6.1.2.1.1.1",true);assertEquals(2,result.rows.size)}
                assertEquals(4,received.get(4,TimeUnit.SECONDS).toInt())
            }finally{executor.shutdownNow()}
        }
    }
    @Test fun exactCommunityIdAndBounds(){
        val packet=reply(42)
        assertEquals("owned device",LiveSnmp.parse(packet,packet.size,42,"owned")!!.value)
        for(bad in listOf(packet.copyOf(packet.size-1),packet+byteArrayOf(1),reply(43),reply(42,"wrong")))
            assertTrue(runCatching{LiveSnmp.parse(bad,bad.size,42,"owned")}.isFailure)
    }
    @Test fun staleOwnerClosesExactSocketAndRejectsFuture(){
        DatagramSocket(0,loop).use{server->
            val current=AtomicBoolean(true)
            scope(server.localPort){current.get()}.use{lease->
                val socket=lease.open("127.0.0.1",server.localPort,500)
                current.set(false);assertFalse(lease.valid());lease.close();assertTrue(socket.isClosed)
                assertTrue(runCatching{lease.open("127.0.0.1",server.localPort,500)}.isFailure)
            }
        }
    }
}
