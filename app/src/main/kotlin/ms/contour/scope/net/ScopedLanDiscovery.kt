package ms.contour.scope.net

import android.system.ErrnoException
import android.system.Os
import android.system.StructPollfd
import android.system.OsConstants
import ms.contour.scope.Models
import org.xmlpull.v1.XmlPullParser
import org.xmlpull.v1.XmlPullParserFactory
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.InputStream
import java.io.StringReader
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URI
import java.nio.ByteBuffer
import java.nio.charset.CodingErrorAction
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.ConcurrentHashMap
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocket

internal data class RouterDescription(val vendor: String, val model: String, val name: String, val presentation: String, val mediaType:String="",val mediaControl:String="")
internal data class GatewayObservation(val address: String, val igd: Boolean, val description: RouterDescription? = null,
    val web: URI? = null, val webCode: Int = 0, val announced: Boolean = false,val media:LiveService?=null)
internal data class PresenceResult(val responses: Map<String, String>, val attempted: Int, val planned: Int)
internal data class PresenceProbe(val attempted: Boolean, val response: String? = null)
internal data class LanHttpResponse(val status: Int, val body: ByteArray, val location: String? = null)
internal object ScopedLanDiscovery {
    private const val XML_LIMIT = 65536
    private const val TIMEOUT = 850
    private val PRESENCE_PORTS = listOf(443,80,554,631,3389)
    private const val PRESENCE_TIMEOUT = 320
    private const val PRESENCE_WORKERS = 16

    /** No DTD, external references, nested-device field borrowing or ambiguous duplicate fields. */
    fun parseDescription(bytes: ByteArray, requireIgd:Boolean = true): RouterDescription? = runCatching {
        require(bytes.isNotEmpty() && bytes.size <= XML_LIMIT)
        val xml = Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT)
            .decode(ByteBuffer.wrap(bytes)).toString()
        require(!xml.contains("<!DOCTYPE", true) && !xml.contains("<!ENTITY", true))
        val parser = XmlPullParserFactory.newInstance().apply { isNamespaceAware = true }.newPullParser()
        parser.setFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL, false)
        parser.setInput(StringReader(xml))
        val fields = linkedMapOf<String, String>()
        var root = false; var device = false; var rootDevices = 0; var tags = 0
        var serviceList=false;var service=false;var mediaType="";var mediaControl="";val media=mutableListOf<Pair<String,String>>()
        val namespace = "urn:schemas-upnp-org:device-1-0"
        val allowed = setOf("deviceType", "manufacturer", "modelName", "friendlyName", "presentationURL")
        while (parser.eventType != XmlPullParser.END_DOCUMENT) {
            if (parser.eventType == XmlPullParser.START_TAG) {
                require(++tags <= 1500 && parser.depth <= 32)
                if (parser.depth == 1) { require(parser.name == "root" && parser.namespace == namespace); root = true }
                if (root && parser.depth == 2 && parser.name == "device") { require(parser.namespace == namespace && ++rootDevices == 1); device = true }
                if(device&&parser.depth==3&&parser.namespace==namespace&&parser.name=="serviceList")serviceList=true
                if(serviceList&&parser.depth==4&&parser.namespace==namespace&&parser.name=="service"){service=true;mediaType="";mediaControl=""}
                if(service&&parser.depth==5&&parser.namespace==namespace&&parser.name in setOf("serviceType","controlURL")){
                    val name=parser.name;val value=parser.nextText().trim();require(value.length<=512&&value.none{it.isISOControl()})
                    if(name=="serviceType"){require(mediaType.isEmpty());mediaType=value}else{require(mediaControl.isEmpty());mediaControl=value}
                }
                if (device && parser.depth == 3 && parser.namespace == namespace && parser.name in allowed) {
                    val name = parser.name
                    require(!fields.containsKey(name))
                    val value = parser.nextText().trim()
                    require(value.length <= (if (name == "presentationURL") 512 else 160))
                    require(value.none { it.isISOControl() })
                    fields[name] = value
                }
            }
            if(parser.eventType==XmlPullParser.END_TAG&&parser.namespace==namespace){
                if(parser.depth==4&&parser.name=="service"&&service){
                    if(mediaType in setOf("urn:schemas-upnp-org:service:ContentDirectory:1","urn:schemas-upnp-org:service:ContentDirectory:2")&&mediaControl.isNotEmpty())media.add(mediaType to mediaControl)
                    service=false
                }
                if(parser.depth==3&&parser.name=="serviceList")serviceList=false
            }
            if (parser.eventType == XmlPullParser.END_TAG && parser.depth == 2 && parser.name == "device") device = false
            parser.next()
        }
        require(rootDevices == 1 && if(requireIgd) LocalDiscoveryPolicy.igd(fields["deviceType"].orEmpty()) else Regex("^urn:schemas-upnp-org:device:[A-Za-z0-9_-]{1,80}:[1-9][0-9]?$").matches(fields["deviceType"].orEmpty()))
        RouterDescription(fields["manufacturer"].orEmpty(), fields["modelName"].orEmpty(), fields["friendlyName"].orEmpty(), fields["presentationURL"].orEmpty(),media.singleOrNull()?.first.orEmpty(),media.singleOrNull()?.second.orEmpty())
    }.getOrNull()

    private fun ensure(owner: LocalDiscoveryPolicy.Owner, deadline: Long) {
        if (!owner.alive() || System.nanoTime() > deadline || Thread.currentThread().isInterrupted ||
            !owner.valid() || System.nanoTime() > deadline) throw java.io.InterruptedIOException("Локальный поиск остановлен")
    }
    // Full physical Network snapshot checks are expensive and never run per byte.
    // The sticky event latch, monotonic deadline and interrupt are checked every
    // byte/chunk; also recheck the live scope periodically and at response boundaries.
    private class ReadGuard(private val owner: LocalDiscoveryPolicy.Owner, private val deadline: Long) {
        private var nextScope = 0L
        fun check(force: Boolean = false) {
            val now = System.nanoTime()
            if (!owner.alive() || now > deadline || Thread.currentThread().isInterrupted)
                throw java.io.InterruptedIOException("Локальный поиск остановлен")
            if (force || nextScope == 0L || now >= nextScope) {
                ensure(owner, deadline); nextScope = System.nanoTime() + 200_000_000L
            }
        }
    }
    private fun numeric(ip: String): InetAddress {
        val n = requireNotNull(LocalDiscoveryPolicy.ipv4(ip))
        return InetAddress.getByAddress(ByteArray(4) { i -> (n ushr (24 - i * 8)).toByte() })
    }
    private fun line(input: InputStream, guard: ReadGuard, max: Int = 4096): String {
        val out = ByteArrayOutputStream()
        while (out.size() <= max) {
            guard.check()
            val b = input.read()
            if (b < 0) throw EOFException()
            if (b == 13) { require(input.read() == 10); return out.toString("ISO-8859-1") }
            require(b in 32..126 || b == 9)
            out.write(b)
        }
        throw java.io.IOException("Слишком длинный заголовок")
    }
    private fun readBytes(input: InputStream, length: Int, out: ByteArrayOutputStream, guard: ReadGuard) {
        require(length in 0..(XML_LIMIT - out.size()))
        var left = length; val buffer = ByteArray(2048)
        while (left > 0) {
            guard.check()
            val n = input.read(buffer, 0, minOf(buffer.size, left))
            if (n < 0) throw EOFException()
            require(n > 0); out.write(buffer, 0, n); left -= n
        }
    }
    /** Bounded HTTP-only parser, no global CookieManager, Authenticator, proxy, auto redirect or decompression. */
    fun readHttp(inputRaw: InputStream, get: Boolean, owner: LocalDiscoveryPolicy.Owner, deadline: Long): LanHttpResponse {
        val input = BufferedInputStream(inputRaw)
        val guard = ReadGuard(owner, deadline); guard.check(force = true)
        val status = Regex("^HTTP/1\\.[01] ([1-5][0-9]{2})(?: .*)?$").matchEntire(line(input, guard))
            ?.groupValues?.get(1)?.toInt() ?: throw java.io.IOException("Нет HTTP-ответа")
        var headers = 0; var bytes = 0; val framing = mutableMapOf<String, String>()
        while (true) {
            val value = line(input, guard); if (value.isEmpty()) break
            bytes += value.length; require(++headers <= 80 && bytes <= 16384)
            val split = value.indexOf(':'); require(split > 0)
            val key = value.substring(0, split).lowercase()
            if (key in setOf("content-length", "transfer-encoding", "content-encoding", "location")) {
                require(framing.put(key, value.substring(split + 1).trim()) == null)
            }
        }
        guard.check(force = true)
        if (!get || status != 200) return LanHttpResponse(status, ByteArray(0), framing["location"])
        require(framing["content-encoding"].let { it == null || it.equals("identity", true) })
        val transfer = framing["transfer-encoding"]
        val length = framing["content-length"]
        require(transfer == null || length == null)
        val out = ByteArrayOutputStream()
        when {
            transfer != null -> {
                require(transfer.equals("chunked", true))
                var chunks = 0
                while (true) {
                    require(++chunks <= 1024)
                    val sizeLine = line(input, guard, 80)
                    require(sizeLine.length in 1..8 && sizeLine.all { it in '0'..'9' || it.lowercaseChar() in 'a'..'f' })
                    val n = sizeLine.toLong(16); require(n <= XML_LIMIT - out.size())
                    if (n == 0L) { require(line(input, guard).isEmpty()); break }
                    readBytes(input, n.toInt(), out, guard); require(line(input, guard, 2).isEmpty())
                }
            }
            length != null -> {
                require(length.isNotEmpty() && length.length <= 8 && length.all { it in '0'..'9' })
                readBytes(input, length.toInt(), out, guard)
            }
            else -> {
                val buffer = ByteArray(2048)
                while (true) {
                    guard.check(); val n = input.read(buffer)
                    if (n < 0) break
                    require(n > 0 && n <= XML_LIMIT - out.size()); out.write(buffer, 0, n)
                }
            }
        }
        guard.check(force = true)
        return LanHttpResponse(status, out.toByteArray(), framing["location"])
    }
    // Shared request/receipt parser; production calls only after exact bound socket/TLS validation.
    fun exchangeHttp(transport: Socket, uri: URI, get: Boolean, owner: LocalDiscoveryPolicy.Owner, deadline: Long, readBody: Boolean = get): LanHttpResponse {
        val gateway = requireNotNull(uri.host)
        require(LocalDiscoveryPolicy.endpoint(uri.toString(), gateway) == uri)
        ensure(owner, deadline)
        val verb = if (get) "GET" else "HEAD"
        val authority = gateway + if (uri.port > 0) ":${uri.port}" else ""
        val request = "$verb ${uri.rawPath} HTTP/1.1\r\nHost: $authority\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n"
        transport.getOutputStream().apply { write(request.toByteArray(Charsets.US_ASCII)); flush() }
        val response = readHttp(transport.getInputStream(), readBody, owner, deadline)
        ensure(owner, deadline); return response
    }

    private fun request(lan: LocalLan, uri: URI, get: Boolean, owner: LocalDiscoveryPolicy.Owner, readBody: Boolean = get, host:String?=lan.manageableGateway): LanHttpResponse? = runCatching {
        val gateway = requireNotNull(host)
        require(lan.onLink(gateway)&&gateway!=lan.ownIp)
        require(LocalDiscoveryPolicy.endpoint(uri.toString(), gateway) == uri)
        val deadline = System.nanoTime() + 3_000_000_000L
        val port = if (uri.port > 0) uri.port else if (uri.scheme == "https") 443 else 80
        ensure(owner, deadline)
        Socket().use { socket ->
            if (!owner.track(socket)) throw java.io.InterruptedIOException("Локальный поиск остановлен")
            try {
            lan.network.bindSocket(socket); socket.bind(InetSocketAddress(lan.address, 0)); socket.soTimeout = TIMEOUT
            ensure(owner, deadline); socket.connect(InetSocketAddress(numeric(gateway), port), TIMEOUT)
            ensure(owner, deadline)
            if (uri.scheme == "https") {
                val context = SSLContext.getInstance("TLS").apply { init(null, null, null) }
                (context.socketFactory.createSocket(socket, gateway, port, true) as SSLSocket).use { tls ->
                    tls.soTimeout = TIMEOUT
                    tls.sslParameters = tls.sslParameters.apply { endpointIdentificationAlgorithm = "HTTPS" }
                    tls.startHandshake(); ensure(owner, deadline); exchangeHttp(tls, uri, get, owner, deadline, readBody)
                }
            } else exchangeHttp(socket, uri, get, owner, deadline, readBody)
            } finally { owner.forget(socket) }
        }
    }.getOrNull()

    // One explicit same-numeric-gateway redirect may be revalidated, not
    // automatically followed by the transport. Never follow foreign, insecure
    // downgrade, login tokens or a second redirect.
    private fun probeWeb(lan: LocalLan, uri: URI, owner: LocalDiscoveryPolicy.Owner, host:String?=lan.manageableGateway): Pair<URI, Int>? {
        val gateway = host ?: return null
        fun observe(url: URI): LanHttpResponse? {
            val head = request(lan, url, false, owner,host=gateway) ?: return null
            // A server may not implement HEAD. One bounded read-only GET of
            // this exact URL, response headers only, never retain page content.
            return if (head.status in setOf(405,501) && owner.valid()) request(lan, url, true, owner, readBody = false,host=gateway) else head
        }
        val first = observe(uri) ?: return null
        if (LocalDiscoveryPolicy.eligibleWebStatus(first.status) && owner.valid()) return uri to first.status
        val next = LocalDiscoveryPolicy.webRedirect(uri, first.status, first.location, gateway) ?: return null
        if (!owner.valid()) return null
        val second = observe(next) ?: return null
        return if (LocalDiscoveryPolicy.eligibleWebStatus(second.status) && owner.valid()) next to second.status else null
    }
    fun observedDeviceHttps(lan:LocalLan,host:String,port:Int,owner:LocalDiscoveryPolicy.Owner):URI? {
        if(port !in setOf(443,8443)||!lan.onLink(host)||host==lan.ownIp||!owner.valid())return null
        val uri=LocalDiscoveryPolicy.endpoint("https://$host:$port/",host)?:return null
        val response=request(lan,uri,false,owner,host=host)?:return null
        return uri.takeIf{LocalDiscoveryPolicy.eligibleWebStatus(response.status)&&owner.valid()}
    }
    fun deviceDescriptionUrl(lan:LocalLan,host:String,devices:List<Models.DiscoveredDevice>):URI? {
        if(!lan.onLink(host)||host==lan.ownIp)return null
        val raw=devices.filter{it.ip==host&&it.protocol=="SSDP/UPnP"}.map{it.location.orEmpty()}.filter{it.isNotBlank()}.distinct()
        val urls=raw.mapNotNull{LocalDiscoveryPolicy.endpoint(it,host)}.distinct()
        return urls.singleOrNull()?.takeIf{raw.size==1}
    }
    fun observedDeviceDescription(lan:LocalLan,host:String,devices:List<Models.DiscoveredDevice>,owner:LocalDiscoveryPolicy.Owner):GatewayObservation? {
        val url=deviceDescriptionUrl(lan,host,devices)?:return null
        val response=request(lan,url,true,owner,host=host)?.takeIf{it.status==200}?:return null
        val desc=parseDescription(response.body,false)?:return null
        val web=LocalDiscoveryPolicy.presentation(desc.presentation,url,host)?.let{probeWeb(lan,it,owner,host)}
        val control=LocalDiscoveryPolicy.presentation(desc.mediaControl,url,host)?.takeIf{desc.mediaType.isNotEmpty()&&(url.scheme!="https"||it.scheme=="https")}
        val media=control?.let{LiveService(host,if(it.port>0)it.port else if(it.scheme=="https")443 else 80,"DLNA",LiveEvidence.ANNOUNCED,it.toString(),url.toString(),desc.mediaType)}
        return if(owner.valid())GatewayObservation(host,false,desc,web?.first,web?.second?:0,web!=null,media) else null
    }
    fun gateway(lan: LocalLan, devices: List<Models.DiscoveredDevice>, owner: LocalDiscoveryPolicy.Owner): GatewayObservation? {
        val address = lan.gatewayIp ?: return null
        val gateway = lan.manageableGateway ?: return GatewayObservation(address, false)
        if (!owner.valid()) return null
        val evidence = devices.filter { it.ip == gateway && it.protocol == "SSDP/UPnP" && LocalDiscoveryPolicy.igd(it.services.orEmpty()) }
        val locations = evidence.mapNotNull { LocalDiscoveryPolicy.endpoint(it.location.orEmpty(), gateway) }.distinct()
        val descriptionUrl = locations.singleOrNull()
        val description = descriptionUrl?.let { request(lan, it, true, owner) }?.takeIf { it.status == 200 }?.let { parseDescription(it.body) }
        val presentation = if (descriptionUrl != null && description != null) LocalDiscoveryPolicy.presentation(description.presentation, descriptionUrl, gateway) else null
        if (!owner.valid()) return null
        if (presentation != null) {
            val confirmed = probeWeb(lan, presentation, owner)
            if (confirmed != null && owner.valid())
                return GatewayObservation(address, true, description, confirmed.first, confirmed.second, true)
        }
        // Independent root web observations; never follow redirects or relax TLS.
        val roots = listOfNotNull(LocalDiscoveryPolicy.endpoint("https://$gateway/", gateway), LocalDiscoveryPolicy.endpoint("http://$gateway/", gateway))
        var selected: URI? = null; var code = 0
        for (root in roots) {
            if (!owner.valid()) return null
            val confirmed = probeWeb(lan, root, owner)
            if (confirmed != null && selected == null) { selected = confirmed.first; code = confirmed.second }
        }
        return if (owner.valid()) GatewayObservation(address, evidence.isNotEmpty(), description, selected, code) else null
    }

    private fun refused(error: Throwable): Boolean {
        var cause: Throwable? = error; var depth = 0
        while (cause != null && depth++ < 8) {
            if (cause is ErrnoException && cause.errno == OsConstants.ECONNREFUSED) return true
            cause = cause.cause
        }
        return false
    }
    internal fun echoMatches(answer:ByteArray,length:Int,nonce:ByteArray):Boolean =
        nonce.size==16 && length in 24..answer.size && answer[0]==0.toByte() && answer[1]==0.toByte() &&
            answer.copyOfRange(8,24).contentEquals(nonce)

    /** Android may deny unprivileged ICMP; never evade that restriction. Bind both the
     * ping socket and source address to the same selected physical Network. */
    private fun echo(lan:LocalLan,ip:String,owner:LocalDiscoveryPolicy.Owner):PresenceProbe {
        var attempted=false
        val fd=runCatching{Os.socket(OsConstants.AF_INET,OsConstants.SOCK_DGRAM,OsConstants.IPPROTO_ICMP)}.getOrNull()
            ?:return PresenceProbe(false)
        val close=java.io.Closeable { runCatching{Os.close(fd)} }
        if(!owner.track(close))return PresenceProbe(false)
        try {
            lan.network.bindSocket(fd);Os.bind(fd,lan.address,0)
            if(!owner.valid())return PresenceProbe(false)
            Os.connect(fd,numeric(ip),0)
            val request=ByteArray(24)
            request[0]=8;request[1]=0
            val nonce=ByteArray(16).also{java.util.concurrent.ThreadLocalRandom.current().nextBytes(it)}
            System.arraycopy(nonce,0,request,8,nonce.size)
            attempted=true
            if(Os.write(fd,request,0,request.size)!=request.size)return PresenceProbe(true)
            val poll=StructPollfd().apply{this.fd=fd;events=OsConstants.POLLIN.toShort()}
            if(Os.poll(arrayOf(poll),PRESENCE_TIMEOUT)<=0||!owner.valid())return PresenceProbe(true)
            val answer=ByteArray(128);val n=Os.read(fd,answer,0,answer.size)
            val exact=echoMatches(answer,n,nonce)
            return PresenceProbe(true,if(exact&&owner.valid())"ICMP · эхо-ответ" else null)
        }catch(_:Exception){return PresenceProbe(attempted)}
        finally{owner.forget(close);close.close()}
    }

    /** No credentials or protocol guesses. A successful TCP connect or exact refusal
     * establishes presence; silence does not establish absence. */
    private fun tcpPresence(lan:LocalLan,ip:String,port:Int,owner:LocalDiscoveryPolicy.Owner):PresenceProbe =
        Socket().use { socket ->
            if(!owner.track(socket))return@use PresenceProbe(false)
            var attempted=false
            try {
                lan.network.bindSocket(socket);socket.bind(InetSocketAddress(lan.address,0))
                if(!owner.valid())return@use PresenceProbe(false)
                attempted=true;socket.connect(InetSocketAddress(numeric(ip),port),PRESENCE_TIMEOUT)
                PresenceProbe(true,if(owner.valid())"TCP $port · соединение" else null)
            }catch(e:Exception){PresenceProbe(attempted,if(attempted&&owner.valid()&&refused(e))"TCP $port · отказ в соединении" else null)}
            finally{owner.forget(socket)}
        }

    private fun probePresence(lan: LocalLan, ip: String, owner: LocalDiscoveryPolicy.Owner): PresenceProbe {
        if (!owner.valid() || !LocalDiscoveryPolicy.presenceEligible(lan.ownIp, lan.prefix, lan.gatewayIp, ip)) return PresenceProbe(false)
        val ping=echo(lan,ip,owner)
        if(ping.response!=null)return ping
        var attempted=ping.attempted
        for(port in PRESENCE_PORTS){
            if(!owner.valid())return PresenceProbe(attempted)
            val result=tcpPresence(lan,ip,port,owner);attempted=attempted||result.attempted
            if(result.response!=null)return result
        }
        return PresenceProbe(attempted)
    }

    /** Shared bounded dispatch. Production supplies only exact selected-LAN socket
     * transport; an owned test may supply its own loopback connection. */
    fun dispatchPresence(targets: List<String>, owner: LocalDiscoveryPolicy.Owner, probe: (String) -> PresenceProbe): PresenceResult? {
        require(targets.size <= 254 && targets.toSet().size == targets.size && targets.all { LocalDiscoveryPolicy.ipv4(it)?.let(LocalDiscoveryPolicy::privateV4) == true })
        if (!owner.valid()) return null
        if (targets.isEmpty()) return PresenceResult(emptyMap(), 0, 0)
        val next = AtomicInteger(); val attempted = AtomicInteger(); val found = ConcurrentHashMap<String, String>()
        val pool = Executors.newFixedThreadPool(minOf(PRESENCE_WORKERS, targets.size))
        try {
            val workers = List(minOf(PRESENCE_WORKERS, targets.size)) {
                pool.submit {
                    while (owner.valid() && !Thread.currentThread().isInterrupted) {
                        val index = next.getAndIncrement(); if (index >= targets.size) break
                        val ip = targets[index]
                        if (!owner.valid()) break
                        val result = probe(ip)
                        if (result.attempted) attempted.incrementAndGet()
                        if (owner.valid() && result.attempted && result.response != null) found[ip] = result.response
                    }
                }
            }
            workers.forEach { it.get() }
        } finally { pool.shutdownNow() }
        return if (owner.valid()) PresenceResult(found.toSortedMap(), attempted.get(), targets.size) else null
    }
    fun presence(lan: LocalLan, known: Set<String>, owner: LocalDiscoveryPolicy.Owner): PresenceResult? {
        val targets = LocalDiscoveryPolicy.presenceTargets(lan.ownIp, lan.prefix, lan.gatewayIp, known)
        return dispatchPresence(targets, owner) { ip -> probePresence(lan, ip, owner) }
    }

}
