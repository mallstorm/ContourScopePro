package ms.contour.scope.client

/** Portable Microsoft .rdp settings. No password, no untrusted multi-line field injection. */
internal object RdpProfileCodec {
    private fun single(value:String)=value.trim().filterNot(Char::isISOControl)
    fun address(host:String,port:Int):String {
        val h=single(host).removePrefix("[").removeSuffix("]")
        require(h.isNotBlank()&&h.length<=253&&port in 1..65535)
        return if(':' in h)"[$h]:$port" else "$h:$port"
    }
    fun file(host:String,port:Int,user:String,domain:String,fullscreen:Boolean,clipboard:Boolean,admin:Boolean):ByteArray {
        val rows=mutableListOf("full address:s:"+address(host,port))
        if(user.isNotBlank())rows+="username:s:"+(if(domain.isNotBlank())single(domain)+"\\" else "")+single(user)
        rows+="screen mode id:i:"+if(fullscreen)"2" else "1"
        rows+="redirectclipboard:i:"+if(clipboard)"1" else "0"
        rows+="administrative session:i:"+if(admin)"1" else "0"
        rows+="authentication level:i:2";rows+="prompt for credentials:i:1"
        return byteArrayOf(0xff.toByte(),0xfe.toByte())+rows.joinToString("\r\n",postfix="\r\n").toByteArray(Charsets.UTF_16LE)
    }
}
