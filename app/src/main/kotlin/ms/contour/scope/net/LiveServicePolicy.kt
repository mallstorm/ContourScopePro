package ms.contour.scope.net

import ms.contour.scope.Models
import ms.contour.scope.NetworkScope
import ms.contour.scope.ServiceEndpoint

internal enum class LiveEvidence { ANNOUNCED, CONFIRMED, TCP_ONLY }
internal data class LiveService(val host: String, val port: Int, val protocol: String, val evidence: LiveEvidence,
    val uri: String? = null, val location: String = "", val serviceType:String="") {
    val id get() = "$host|$port|$protocol"
    fun endpoint(scope: NetworkScope): ServiceEndpoint = ServiceEndpoint().also {
        it.host = host; it.port = port; it.protocol = protocol; it.service = protocol; it.displayName = "$host:$port"
        it.scope = scope; it.uri = uri.orEmpty(); it.location = location;it.service=serviceType.ifEmpty{protocol}
        it.confidence = if (evidence == LiveEvidence.CONFIRMED) "high" else "low"
        it.evidence = when (evidence) {
            LiveEvidence.ANNOUNCED -> "Объявление локального сервиса"
            LiveEvidence.CONFIRMED -> "Получен ответ протокола"
            LiveEvidence.TCP_ONLY -> "TCP-порт открыт; протокол не определён"
        }
    }
}
internal object LiveServicePolicy {
    val commonPorts = listOf(21,22,23,80,81,443,554,631,990,1883,3389,3390,5900,8080,8443,8883,9100)
    private val mdns = mapOf("_http._tcp.local" to "HTTP", "_https._tcp.local" to "HTTPS",
        "_ssh._tcp.local" to "SSH", "_sftp-ssh._tcp.local" to "SFTP", "_ftp._tcp.local" to "FTP",
        "_ftps._tcp.local" to "FTPS", "_rfb._tcp.local" to "VNC", "_rdp._tcp.local" to "RDP",
        "_rtsp._tcp.local" to "RTSP", "_ipp._tcp.local" to "IPP", "_ipps._tcp.local" to "IPPS",
        "_printer._tcp.local" to "PRINTER", "_snmp._udp.local" to "SNMP", "_webdav._tcp.local" to "WEBDAV", "_webdavs._tcp.local" to "WEBDAV", "_mqtt._tcp.local" to "MQTT", "_telnet._tcp.local" to "TELNET", "_mqtts._tcp.local" to "MQTT", "_secure-mqtt._tcp.local" to "MQTT", "_vnc._tcp.local" to "VNC")
    private val uriProtocols = mapOf("SSH" to "ssh","SFTP" to "sftp","FTP" to "ftp","FTPS" to "ftps",
        "VNC" to "vnc","RDP" to "rdp","WEBDAV" to "webdav","TELNET" to "telnet","MQTT" to "mqtt","SNMP" to "snmp")
    fun rtspPath(host:String,port:Int,path:String):String?{
        if(LocalDiscoveryPolicy.ipv4(host)?.let(LocalDiscoveryPolicy::privateV4)!=true||port !in 1..65535||
            path.length !in 1..512||!path.startsWith("/")||path.startsWith("//")||path.any{it.code !in 33..126||it in "%?#@\\\""}||
            path.split('/').any{it=="."||it==".."})return null
        return runCatching{java.net.URI("rtsp://$host:$port$path")}.getOrNull()?.takeIf{it.host==host&&it.port==port&&it.rawPath==path&&it.rawUserInfo==null&&it.rawQuery==null&&it.rawFragment==null}?.toString()
    }
    fun safeServiceUri(protocol: String, host: String, port: Int): String? {
        if (LocalDiscoveryPolicy.ipv4(host)?.let(LocalDiscoveryPolicy::privateV4) != true || port !in 1..65535) return null
        if (protocol in setOf("HTTP","HTTPS")) return LocalDiscoveryPolicy.endpoint("${protocol.lowercase()}://$host:$port/",host)?.toString()
        val scheme = uriProtocols[protocol] ?: return null
        return "$scheme://$host:$port" + if (protocol in setOf("FTP","FTPS","SFTP","WEBDAV")) "/" else ""
    }
    fun discovered(device: Models.DiscoveredDevice, host: String): LiveService? {
        if (device.ip != host || LocalDiscoveryPolicy.ipv4(host)?.let(LocalDiscoveryPolicy::privateV4) != true) return null
        if (device.protocol == "ONVIF WS-Discovery") {
            val offered = device.location.orEmpty().trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            val exact = offered.mapNotNull { LocalDiscoveryPolicy.endpoint(it,host) }.distinct()
            if (offered.isEmpty() || exact.size != 1 || offered.size != exact.size) return null
            val url = exact.single(); val port = if (url.port > 0) url.port else if (url.scheme == "https") 443 else 80
            return LiveService(host,port,"ONVIF",LiveEvidence.ANNOUNCED,url.toString(),url.toString())
        }
        if (device.protocol != "mDNS/DNS-SD" || device.port !in 1..65535 || device.port==5353) return null
        val serviceType=device.services.orEmpty().substringBefore(" · ").trim().trimEnd('.').lowercase()
        val protocol=mdns[serviceType]?:return null
        val uri=when(serviceType){ "_mqtts._tcp.local","_secure-mqtt._tcp.local"->"mqtts://$host:${device.port}";"_webdavs._tcp.local"->"webdavs://$host:${device.port}/";else->safeServiceUri(protocol,host,device.port) }
        return LiveService(host,device.port,protocol,LiveEvidence.ANNOUNCED,uri)
    }
    fun scanned(result: Models.PortResult, host: String, https: String? = null): LiveService? {
        if (!result.open || result.ip != host || result.port !in commonPorts || LocalDiscoveryPolicy.ipv4(host)?.let(LocalDiscoveryPolicy::privateV4)!=true)return null
        val web = https?.let { LocalDiscoveryPolicy.endpoint(it,host) }
        if(web != null && web.scheme=="https" && (if(web.port>0)web.port else 443)==result.port)
            return LiveService(host,result.port,"HTTPS",LiveEvidence.CONFIRMED,web.toString())
        val protocol = result.service.orEmpty().uppercase()
        val exact = result.confidence == "high" && protocol in setOf("RDP","HTTP","RTSP","SSH","FTP","VNC")
        if(!exact)return LiveService(host,result.port,"TCP",LiveEvidence.TCP_ONLY)
        return LiveService(host,result.port,protocol,LiveEvidence.CONFIRMED,safeServiceUri(protocol,host,result.port))
    }
    fun merge(services: List<LiveService>): List<LiveService> = services.groupBy { it.id }.values.map { group ->
        group.firstOrNull { it.evidence == LiveEvidence.CONFIRMED } ?: group.first()
    }.sortedWith(compareBy({it.port},{it.protocol}))
}

/** Single-use in-process permit; not an external app privilege boundary. */
internal class LiveLaunchPermit(val service:LiveService,val lan:LocalLan,private val owner:LocalDiscoveryPolicy.Owner,val scope:NetworkScope){
    fun valid(ep:ServiceEndpoint)=owner.valid()&&lan.onLink(service.host)&&service.host!=lan.ownIp&&ep.host==service.host&&ep.port==service.port&&ep.protocol==service.protocol&&ep.uri==service.uri.orEmpty()&&ep.location==service.location&&(service.serviceType.isEmpty()||ep.service==service.serviceType)&&ep.scope?.id==scope.id
    fun current()=owner.valid()
    fun socketLease(ep:ServiceEndpoint):LiveClientSocket?{
        if(!valid(ep)||service.protocol !in setOf("VNC","TELNET","MQTT","SSH","SFTP"))return null
        val ip=LocalDiscoveryPolicy.ipv4(ep.host)?:return null
        val numeric=java.net.InetAddress.getByAddress(ByteArray(4){i->(ip ushr (24-i*8)).toByte()})
        lateinit var lease:LiveClientSocket
        lease=LiveClientSocket(ep.host,ep.port,numeric,{valid(ep)},
            {socket->lan.network.bindSocket(socket);socket.bind(java.net.InetSocketAddress(lan.address,0))},
            {owner.forget(lease)})
        return lease.takeIf{owner.track(it)}
    }
    fun fileSocketScope(ep:ServiceEndpoint):LiveFileSocketScope?{
        if(!valid(ep)||service.protocol !in setOf("FTP","FTPS","WEBDAV","DLNA"))return null
        val ip=LocalDiscoveryPolicy.ipv4(ep.host)?:return null
        val numeric=java.net.InetAddress.getByAddress(ByteArray(4){i->(ip ushr (24-i*8)).toByte()})
        lateinit var scope:LiveFileSocketScope
        scope=LiveFileSocketScope(ep.host,ep.port,numeric,ep.protocol in setOf("FTP","FTPS"),{valid(ep)},
            {socket->lan.network.bindSocket(socket);socket.bind(java.net.InetSocketAddress(lan.address,0))},
            {owner.forget(scope)})
        return scope.takeIf{owner.track(it)}
    }
    fun udpScope(ep:ServiceEndpoint):LiveUdpScope?{
        if(!valid(ep)||service.protocol!="SNMP"||service.evidence==LiveEvidence.TCP_ONLY)return null
        val ip=LocalDiscoveryPolicy.ipv4(ep.host)?:return null
        val numeric=java.net.InetAddress.getByAddress(ByteArray(4){i->(ip ushr (24-i*8)).toByte()})
        lateinit var scope:LiveUdpScope
        scope=LiveUdpScope(ep.host,ep.port,numeric,{valid(ep)},
            {socket->lan.network.bindSocket(socket);socket.bind(java.net.InetSocketAddress(lan.address,0))},
            {owner.forget(scope)})
        return scope.takeIf{owner.track(it)}
    }
    fun track(resource:java.io.Closeable)=owner.track(resource)
    fun forget(resource:java.io.Closeable)=owner.forget(resource)
    fun tcpCheck(ep:ServiceEndpoint):Boolean{
        if(!valid(ep))return false
        val ip=LocalDiscoveryPolicy.ipv4(ep.host)?:return false
        val numeric=java.net.InetAddress.getByAddress(ByteArray(4){i->(ip ushr (24-i*8)).toByte()})
        return runCatching{
            java.net.Socket().use{socket->
                if(!owner.track(socket))return false
                try{lan.network.bindSocket(socket);socket.bind(java.net.InetSocketAddress(lan.address,0))
                    if(!valid(ep))return false
                    socket.connect(java.net.InetSocketAddress(numeric,ep.port),850);valid(ep)
                }finally{owner.forget(socket)}
            }
        }.getOrDefault(false)
    }
}
internal object LiveLaunchRegistry{
    const val EXTRA="contour_live_service_grant"
    private var pending:Pair<String,LiveLaunchPermit>?=null
    @Synchronized fun issue(permit:LiveLaunchPermit):String{val id=java.util.UUID.randomUUID().toString();pending=id to permit;return id}
    @Synchronized fun discard(id:String){if(pending?.first==id)pending=null}
    @Synchronized fun take(id:String,ep:ServiceEndpoint):LiveLaunchPermit?{
        val pair=pending?:return null;if(pair.first!=id)return null;pending=null;return pair.second.takeIf{it.valid(ep)}
    }
}
