package ms.contour.scope.network

import okhttp3.ConnectionPool
import okhttp3.Dns
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okhttp3.Call
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.Proxy
import java.net.UnknownHostException
import java.net.URL
import java.util.concurrent.TimeUnit
import javax.net.SocketFactory

/** One HTTP hop. No connection pooling across address policies; TLS uses the original URL hostname. */
internal class PinnedHttpConnection(
    target:URL,private val addresses:List<InetAddress>, private val factory:SocketFactory?,
    private val deadlineMs:Long
):HttpURLConnection(target){
    private var response:Response?=null
    private var call:Call?=null
    override fun connect() {
        if(response!=null)return
        val builder=Request.Builder().url(url.toString()).method(requestMethod,null)
        val expected=builder.build().url.host
        super.getRequestProperties().forEach{(k,values)->values.forEach{builder.addHeader(k,it)}}
        val client=OkHttpClient.Builder()
            .dns(object: Dns {
                override fun lookup(hostname:String):List<InetAddress> =
                    if(hostname.equals(expected,true)) addresses else throw UnknownHostException("Unexpected DNS lookup")
            })
            .proxy(Proxy.NO_PROXY).followRedirects(false).followSslRedirects(false)
            .connectionPool(ConnectionPool(0,1,TimeUnit.SECONDS))
            .connectTimeout(connectTimeout.toLong().coerceAtLeast(1),TimeUnit.MILLISECONDS)
            .readTimeout(readTimeout.toLong().coerceAtLeast(1),TimeUnit.MILLISECONDS)
            .callTimeout(deadlineMs.coerceAtLeast(1),TimeUnit.MILLISECONDS)
            .apply{factory?.let{socketFactory(it)}}.build()
        val next=client.newCall(builder.build());call=next
        response=next.execute();connected=true
    }
    private fun reply():Response { connect();return requireNotNull(response) }
    override fun getResponseCode()=reply().code
    override fun getHeaderField(name:String?)=if(name==null)"HTTP ${reply().code} ${reply().message}" else reply().header(name)
    override fun getContentType()=reply().header("Content-Type")
    override fun getInputStream()=requireNotNull(reply().body).byteStream()
    override fun getErrorStream()=response?.takeIf{it.code>=400}?.body?.byteStream()
    override fun disconnect(){response?.close();call?.cancel();response=null;call=null;connected=false}
    override fun usingProxy()=false
}
