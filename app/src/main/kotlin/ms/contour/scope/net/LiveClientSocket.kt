package ms.contour.scope.net

import java.io.Closeable
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.atomic.AtomicBoolean

/**
 * One explicit client session, one numeric peer/port, no DNS, fallback or proxy.
 * The production constructor is only reached via LiveLaunchPermit's exact LAN.
 * Its tracked socket is closed before a stale scope can be reused.
 */
class LiveClientSocket internal constructor(
    private val host:String,private val port:Int,private val peer:InetAddress,
    current:()->Boolean,private val bind:(Socket)->Unit,private val detach:()->Unit
):Closeable{
    private val owner=LocalDiscoveryPolicy.Owner(current)
    private val used=AtomicBoolean(false)
    private val closed=AtomicBoolean(false)
    fun valid()=!closed.get()&&owner.valid()
    fun check(){if(!valid())throw IOException("Локальная сеть или сеанс изменились")}
    fun connect(requestHost:String,requestPort:Int,timeout:Int):Socket{
        if(requestHost!=host||requestPort!=port||port !in 1..65535||peer.hostAddress!=host||
            timeout !in 1..15000||!used.compareAndSet(false,true))throw IOException("Адрес или сеанс не совпадают")
        check()
        val socket=Socket()
        if(!owner.track(socket))throw IOException("Сеанс закрыт")
        try{
            bind(socket);check()
            socket.connect(InetSocketAddress(peer,port),timeout);check()
            return socket
        }catch(e:Exception){close();throw e}
    }
    override fun close(){
        if(closed.compareAndSet(false,true)){owner.cancel();detach()}
    }
}
