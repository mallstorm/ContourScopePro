package ms.contour.scope.net

import java.io.Closeable
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.atomic.AtomicBoolean

/** Exact live file endpoint. FTP's only secondary sockets are negotiated
 * high passive data ports on the same numeric peer, never advertised hosts.
 * WebDAV may repeat explicit requests only on the approved port.
 */
class LiveFileSocketScope internal constructor(
    private val host:String,private val port:Int,private val peer:InetAddress,private val ftp:Boolean,
    current:()->Boolean,private val bind:(Socket)->Unit,private val detach:()->Unit
):Closeable{
    private val owner=LocalDiscoveryPolicy.Owner(current)
    private val closed=AtomicBoolean(false)
    private val controlUsed=AtomicBoolean(false)
    private val auxiliaryBusy=AtomicBoolean(false)
    private var auxiliary:Socket?=null
    fun valid()=!closed.get()&&owner.valid()
    internal fun readOwner()=owner
    fun check(){if(!valid())throw IOException("Локальная сеть или файловый сеанс изменились")}
    private fun open(requestHost:String,requestPort:Int,timeout:Int):Socket{
        if(requestHost!=host||peer.hostAddress!=host||requestPort !in 1..65535||timeout !in 1..15000)throw IOException("Адрес файлового сервиса не совпадает")
        check();val socket=Socket()
        if(!owner.track(socket))throw IOException("Сеанс закрыт")
        try{bind(socket);check();socket.connect(InetSocketAddress(peer,requestPort),timeout);check();return socket}
        catch(e:Exception){owner.forget(socket);runCatching{socket.close()};throw e}
    }
    fun control(requestHost:String,requestPort:Int):Socket{
        if(!ftp||requestPort!=port||!controlUsed.compareAndSet(false,true))throw IOException("Нельзя открыть другой FTP-сеанс")
        return try{open(requestHost,requestPort,10000)}catch(e:Exception){close();throw e}
    }
    fun passive(receipt:LivePassiveEndpoint):Socket{val dataPort=receipt.consume(host)?:throw IOException("Пассивный ответ устарел или чужой");return auxiliary(host,dataPort,true)}
    fun request(requestHost:String,requestPort:Int):Socket=auxiliary(requestHost,requestPort,false)
    @Synchronized private fun auxiliary(requestHost:String,requestPort:Int,passive:Boolean):Socket{
        if(passive){if(!ftp||!controlUsed.get()||requestPort !in 1024..65535)throw IOException("Не подтверждён пассивный порт")}
        else if(ftp||requestPort!=port)throw IOException("Веб-адрес не совпадает")
        if(!auxiliaryBusy.compareAndSet(false,true))throw IOException("Другая передача уже выполняется")
        return try{open(requestHost,requestPort,10000).also{auxiliary=it}}
        catch(e:Exception){auxiliaryBusy.set(false);throw e}
    }
    @Synchronized fun release(socket:Socket){
        if(auxiliary!==socket)return
        auxiliary=null;owner.forget(socket);runCatching{socket.close()};auxiliaryBusy.set(false)
    }
    override fun close(){if(closed.compareAndSet(false,true)){owner.cancel();detach()}}
}

/** A single-use receipt from an exact EPSV/PASV success reply, not an arbitrary port. */
class LivePassiveEndpoint private constructor(private val host:String,private val port:Int){
    private val used=AtomicBoolean(false)
    internal fun consume(expectedHost:String):Int?=port.takeIf{host==expectedHost&&used.compareAndSet(false,true)}
    companion object{
        fun fromReply(host:String,code:Int,line:String):LivePassiveEndpoint?{
            if(line.length>4096||line.any{it.isISOControl()}||LocalDiscoveryPolicy.ipv4(host)==null)return null
            val port=when(code){
                229->{val m=Regex("^229 [^()]*\\(\\|\\|\\|([0-9]{1,5})\\|\\)[^()]*$").matchEntire(line)?:return null;m.groupValues[1].toIntOrNull()?:return null}
                227->{val m=Regex("^227 [^()]*\\(([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3}),([0-9]{1,3})\\)[^()]*$").matchEntire(line)?:return null
                    val values=m.groupValues.drop(1).map{it.toIntOrNull()?:return null};if(values.any{it !in 0..255}||values.take(4).joinToString(".")!=host)return null
                    values[4]*256+values[5]
                }
                else->return null
            }
            return if(port in 1024..65535)LivePassiveEndpoint(host,port)else null
        }
    }
}
