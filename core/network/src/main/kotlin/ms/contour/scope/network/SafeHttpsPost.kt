package ms.contour.scope.network

import android.net.Network
import okhttp3.ConnectionPool
import okhttp3.Dns
import okhttp3.MediaType
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okio.BufferedSink
import java.io.ByteArrayOutputStream
import java.net.InetAddress
import java.net.Proxy
import java.net.UnknownHostException
import java.util.concurrent.TimeUnit
import javax.net.SocketFactory

/** Explicit non-idempotent HTTPS JSON submission on the selected physical network.
 * One request only: no redirect, retry, system proxy, unvalidated destination, or TLS override. */
object SafeHttpsPost {
    data class Reply(val status: Int, val body: ByteArray)

    fun onNetwork(network: Network, url: String, json: ByteArray, userAgent: String): Reply =
        submit(url, json, userAgent, network::getAllByName, network.socketFactory)

    internal fun submit(url: String, json: ByteArray, userAgent: String,
                        resolve: (String) -> Array<InetAddress>, socketFactory: SocketFactory): Reply {
        require(json.size in 1..16384) { "Недопустимый размер запроса" }
        val target = requireNotNull(SafeHttp.parse(url, true)) { "Требуется HTTPS" }
        require(target.ref == null) { "Фрагмент адреса запрещён" }
        val addresses = AddressGuard.resolveAll(target.host, false, resolve)
        val body = object : RequestBody() {
            override fun contentType(): MediaType = "application/json; charset=UTF-8".toMediaType()
            override fun contentLength(): Long = json.size.toLong()
            override fun isOneShot() = true
            override fun writeTo(sink: BufferedSink) { sink.write(json) }
        }
        val request = Request.Builder().url(target.toString()).post(body).header("Accept","application/json")
            .header("User-Agent", userAgent).build()
        val host = request.url.host
        val client = OkHttpClient.Builder().dns(object : Dns {
            override fun lookup(hostname: String): List<InetAddress> =
                if (hostname.equals(host,true)) addresses else throw UnknownHostException("Unexpected DNS lookup")
        }).socketFactory(socketFactory).proxy(Proxy.NO_PROXY).followRedirects(false)
            .followSslRedirects(false).retryOnConnectionFailure(false)
            .connectionPool(ConnectionPool(0,1,TimeUnit.SECONDS)).connectTimeout(8,TimeUnit.SECONDS)
            .readTimeout(10,TimeUnit.SECONDS).callTimeout(22,TimeUnit.SECONDS).build()
        return client.newCall(request).execute().use { response ->
            if (!response.isSuccessful) return@use Reply(response.code,ByteArray(0))
            val out = ByteArrayOutputStream()
            response.body?.byteStream()?.use { input ->
                val buffer = ByteArray(4096)
                while (true) {
                    if (Thread.currentThread().isInterrupted) throw InterruptedException()
                    val count = input.read(buffer)
                    if (count < 0) break
                    require(out.size() + count <= 262144) { "Ответ регистрации слишком большой" }
                    out.write(buffer,0,count)
                }
            }
            Reply(response.code,out.toByteArray())
        }
    }
}
