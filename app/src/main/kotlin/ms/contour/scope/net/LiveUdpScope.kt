package ms.contour.scope.net

import java.io.Closeable
import java.io.IOException
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.util.concurrent.atomic.AtomicBoolean

/** Connected UDP only to the exact observed peer and port, one outstanding query. */
class LiveUdpScope internal constructor(
    private val host:String,private val port:Int,private val peer:InetAddress,
    current:()->Boolean,private val bind:(DatagramSocket)->Unit,private val detach:()->Unit
):Closeable{
    private val owner=LocalDiscoveryPolicy.Owner(current)
    private val closed=AtomicBoolean(false)
    private val busy=AtomicBoolean(false)
    private var active:DatagramSocket?=null
    fun valid()=!closed.get()&&owner.valid()
    fun check(){if(!valid())throw IOException("Локальная сеть или запрос SNMP изменились")}
    @Synchronized fun open(requestHost:String,requestPort:Int,timeout:Int):DatagramSocket{
        if(requestHost!=host||requestPort!=port||peer.hostAddress!=host||timeout !in 1..5000||!busy.compareAndSet(false,true))throw IOException("UDP-адрес или запрос не совпадает")
        var socket:DatagramSocket?=null
        try{
            check();val owned=DatagramSocket(null as java.net.SocketAddress?);socket=owned
            if(!owner.track(owned))throw IOException("Запрос отменён")
            bind(owned);check();owned.connect(InetSocketAddress(peer,port));owned.soTimeout=timeout;check()
            active=owned;return owned
        }catch(e:Exception){socket?.let{owner.forget(it);it.close()};busy.set(false);throw e}
    }
    @Synchronized fun release(socket:DatagramSocket){if(active===socket){active=null;owner.forget(socket);socket.close();busy.set(false)}}
    override fun close(){if(closed.compareAndSet(false,true)){owner.cancel();detach()}}
}
