package ms.contour.scope.proto

import ms.contour.scope.net.LiveUdpScope
import java.net.DatagramPacket
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicInteger
import java.io.IOException

/** Explicit v2c GET/GETNEXT only. Community is sent unencrypted, as defined by SNMPv2c. */
internal object LiveSnmp {
    data class Result(val rows:List<Snmp.VarBind>,val capped:Boolean)
    private val ids=AtomicInteger(6000)
    private fun oid(text:String):List<Long> {
        val parts=text.trim().trimStart('.').split('.')
        require(parts.size in 2..64 && parts.all{it.isNotEmpty()&&it.length<=10&&it.all(Char::isDigit)})
        return parts.map{it.toLong()}.also{require(it[0] in 0..2&&it[1]>=0&&(it[0]==2L||it[1]<=39)&&it.all{n->n in 0..4294967295L})}
    }
    private fun greater(a:List<Long>,b:List<Long>):Boolean{
        for(i in 0 until minOf(a.size,b.size))if(a[i]!=b[i])return a[i]>b[i]
        return a.size>b.size
    }
    fun read(lease:LiveUdpScope,host:String,port:Int,community:String,requested:String,walk:Boolean):Result{
        require(community.isNotEmpty()&&community.toByteArray().size<=1024&&community.none{it.code<32||it.code==127})
        val base=oid(requested);var current=base;val rows=ArrayList<Snmp.VarBind>()
        val deadline=System.nanoTime()+30_000_000_000L
        repeat(if(walk)64 else 1){
            lease.check()
            val timeout=((deadline-System.nanoTime())/1_000_000).coerceAtMost(5000).toInt()
            if(timeout<=0)throw IOException("Время чтения SNMP истекло")
            val id=ids.updateAndGet{if(it==Int.MAX_VALUE)6000 else it+1}
            val request=Snmp.message(community,if(walk)0xA1 else 0xA0,id,current.joinToString("."))
            val socket=try{lease.open(host,port,timeout)}catch(e:Exception){request.fill(0);throw e}
            val reply=ByteArray(65535)
            try{
                lease.check();socket.send(DatagramPacket(request,request.size,socket.inetAddress,socket.port))
                val packet=DatagramPacket(reply,reply.size);socket.receive(packet);lease.check()
                require(packet.address==socket.inetAddress&&packet.port==socket.port)
                val value=parse(reply,packet.length,id,community)?:return Result(rows,false)
                val next=oid(value.oid)
                if(!walk){require(next==current);rows.add(value);return Result(rows,false)}
                if(next.size<base.size||next.subList(0,base.size)!=base)return Result(rows,false)
                require(greater(next,current)){"SNMP вернул повтор или обратный OID"}
                rows.add(value);current=next
            }finally{request.fill(0);reply.fill(0);lease.release(socket)}
        }
        lease.check();return Result(rows,true)
    }
    private class Ber(private val bytes:ByteArray,private var p:Int,private val end:Int){
        fun tag():Int{require(p<end);return bytes[p].toInt() and 255}
        fun field(expected:Int):Ber{
            require(tag()==expected);p++;val first=tag();p++
            var n=first
            if(first>=128){val count=first and 127;require(count in 1..3&&p+count<=end);n=0;repeat(count){n=(n shl 8) or tag();p++};require(n>=128)}
            require(n<=end-p);val part=Ber(bytes,p,p+n);p+=n;return part
        }
        fun done(){require(p==end)}
        fun data():ByteArray=bytes.copyOfRange(p,end)
        fun number():Int{val x=field(2).data();require(x.size in 1..4);var n=if(x[0]<0)-1 else 0;for(b in x)n=(n shl 8) or (b.toInt() and 255);return n}
    }
    private fun decodeOid(x:ByteArray):String{
        val arcs=ArrayList<Long>();var n=0L;var pending=false
        for(b in x){require(n<=4294967295L+80);n=(n shl 7) or (b.toLong() and 127);pending=b.toInt() and 128!=0
            if(!pending){require(n<=4294967295L+80&&arcs.size<63);arcs.add(n);n=0}}
        require(!pending&&arcs.isNotEmpty());val first=arcs.removeAt(0);val a=if(first<40)0 else if(first<80)1 else 2
        return (listOf(a.toLong(),first-40*a)+arcs).joinToString(".")
    }
    internal fun parse(bytes:ByteArray,length:Int,id:Int,community:String):Snmp.VarBind?{
        require(length in 1..bytes.size);val outer=Ber(bytes,0,length);val root=outer.field(0x30);outer.done()
        require(root.number()==1)
        val actual=root.field(4).data();val expected=community.toByteArray()
        try{require(MessageDigest.isEqual(actual,expected))}finally{actual.fill(0);expected.fill(0)}
        val pdu=root.field(0xA2);root.done();require(pdu.number()==id);require(pdu.number()==0);require(pdu.number()==0)
        val list=pdu.field(0x30);pdu.done();val vb=list.field(0x30);list.done()
        val name=decodeOid(vb.field(6).data());val tag=vb.tag();val value=vb.field(tag).data();vb.done()
        if(tag in 0x80..0x82){require(value.isEmpty());return null}
        require(value.size<=8192)
        val display=when(tag){
            4->if(value.any{(it.toInt() and 255) in 0..8||(it.toInt() and 255) in 14..31})value.joinToString(":"){"%02x".format(it.toInt() and 255)}else String(value,Charsets.UTF_8)
            6->decodeOid(value)
            2->java.math.BigInteger(value).toString()
            0x41,0x42,0x43,0x46->java.math.BigInteger(1,value).let{if(tag==0x43)Snmp.uptime(it.also{n->require(n.bitLength()<=63)}.toLong()) else it.toString()}
            0x40->{require(value.size==4);value.joinToString("."){(it.toInt() and 255).toString()}}
            5->{require(value.isEmpty());""}
            else->throw IOException("Неподдерживаемый тип SNMP")
        }
        return Snmp.VarBind(name,display)
    }
}
