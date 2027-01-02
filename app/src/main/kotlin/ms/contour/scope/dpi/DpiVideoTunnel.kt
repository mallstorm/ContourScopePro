package ms.contour.scope.dpi

import ms.contour.scope.network.Socks5
import java.io.BufferedInputStream
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Semaphore
import java.util.concurrent.atomic.AtomicLong

/** Only the visible test browser uses this temporary gateway. It has exactly
 * one SOCKS exit, no direct fallback, no TLS interception, and does not log URLs.
 * CDN bytes are encrypted transport bytes, not a claim of decoded video. */
internal class DpiVideoTunnel(private val socksPort: Int, private val current: () -> Boolean) : AutoCloseable {
    private val server = ServerSocket(0, 24, InetAddress.getByName("127.0.0.1"))
    private val workers = Executors.newCachedThreadPool { r -> Thread(r,"dpi-video-connect").apply { isDaemon=true } }
    private val slots=Semaphore(16)
    private val sockets=ConcurrentHashMap.newKeySet<Socket>()
    private val media=AtomicLong()
    private val total=AtomicLong()
    val port get()=server.localPort
    val mediaBytes get()=media.get()
    val bytes get()=total.get()
    init {
        workers.execute {
            while (!server.isClosed) {
                val client=try { server.accept() } catch (_:IOException) { break }
                if (!slots.tryAcquire()) { client.close();continue }
                sockets+=client
                try { workers.execute { try { handle(client) } finally { slots.release();sockets-=client;runCatching { client.close() } } } }
                catch (_:Exception) { slots.release();sockets-=client;runCatching { client.close() } }
            }
        }
    }

    private fun handle(client:Socket) {
        try {
            client.soTimeout=10_000
            val input=BufferedInputStream(client.getInputStream())
            val output=client.getOutputStream()
            val host=readConnect(input)
            if(host==null || !current() || total.get()>=MAX_BYTES) {
                output.write("HTTP/1.1 403 Forbidden\r\nConnection: close\r\nContent-Length: 0\r\n\r\n".toByteArray());return
            }
            val upstream=try { Socks5.connect("127.0.0.1",socksPort,host,443,10_000) } catch (_:IOException) {
                output.write("HTTP/1.1 502 Bad Gateway\r\nConnection: close\r\nContent-Length: 0\r\n\r\n".toByteArray());return
            }
            sockets+=upstream
            try {
                if(!current() || server.isClosed)return
                client.soTimeout=45_000;upstream.soTimeout=45_000
                output.write("HTTP/1.1 200 Connection Established\r\n\r\n".toByteArray());output.flush()
                val upload=workers.submit {
                    try { input.copyTo(upstream.getOutputStream());upstream.getOutputStream().flush() }
                    catch (_:IOException) {} finally { runCatching { upstream.shutdownOutput() } }
                }
                try {
                    val source=upstream.getInputStream()
                    val buf=ByteArray(16_384)
                    while(current() && !server.isClosed) {
                        val n=source.read(buf)
                        if(n<0)break
                        if(total.addAndGet(n.toLong())>MAX_BYTES)break
                        output.write(buf,0,n);output.flush()
                        if(isMedia(host))media.addAndGet(n.toLong())
                    }
                } finally { upload.cancel(true) }
            } finally { sockets-=upstream;runCatching { upstream.close() } }
        } catch (_:Exception) {}
    }

    override fun close() {
        runCatching { server.close() }
        sockets.forEach { runCatching { it.close() } }
        workers.shutdownNow()
    }

    companion object {
        const val MAX_BYTES=32L*1024*1024
        private val domains=listOf("youtube.com","youtu.be","googlevideo.com","ytimg.com","ggpht.com","googleapis.com",
            "google.com","gstatic.com","googleusercontent.com","doubleclick.net","googleadservices.com","googlesyndication.com")
        private val hostPattern=Regex("[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?(?:\\.[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?)+")
        internal fun allowed(host:String)=host.length<=253 && hostPattern.matches(host) && domains.any { host==it || host.endsWith(".$it") }
        internal fun isMedia(host:String)=host.endsWith(".googlevideo.com")
        /** Read exactly the header, not the TLS bytes buffered behind it. */
        internal fun readConnect(input:java.io.InputStream):String? {
            val bytes=java.io.ByteArrayOutputStream()
            var state=0
            while(bytes.size()<16_384) {
                val b=input.read()
                if(b<0)return null
                bytes.write(b)
                state=when {
                    state==0 && b==13 -> 1
                    state==1 && b==10 -> 2
                    state==2 && b==13 -> 3
                    state==3 && b==10 -> 4
                    b==13 -> 1
                    else -> 0
                }
                if(state==4)break
            }
            if(state!=4)return null
            val head=bytes.toString("ISO-8859-1")
            val first=Regex("CONNECT ([a-zA-Z0-9.-]+):443 HTTP/1\\.[01]").matchEntire(head.substringBefore("\r\n"))?:return null
            return first.groupValues[1].lowercase(java.util.Locale.ROOT).takeIf(::allowed)
        }
    }
}
