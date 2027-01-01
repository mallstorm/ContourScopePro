package ms.contour.scope.network

import android.net.Network
import okhttp3.ConnectionPool
import okhttp3.Credentials
import okhttp3.Dns
import okhttp3.Call
import okhttp3.EventListener
import okhttp3.MediaType
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okio.BufferedSink
import java.io.ByteArrayOutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Proxy
import java.net.UnknownHostException
import java.util.concurrent.TimeUnit
import javax.net.SocketFactory

/** Explicit, non-idempotent HTTPS submission: one request, no redirect,
 * silent fallback, retry or TLS override. Never logs bodies or credentials. */
object SafeHttpsPost {
    data class Reply(val status: Int, val body: ByteArray)
    enum class Phase { DNS, TCP, TLS, SEND, RESPONSE }
    class Failure(val phase: Phase, val maybeSent: Boolean, cause: Throwable) :
        java.io.IOException("HTTPS request failed at ${phase.name}",cause)

    /** An authenticated HTTP CONNECT inlet owned by this operation, not a
     * system/ambient proxy. Only the caller's exact allowed HTTPS host is accepted. */
    class LocalProxy(val port: Int, val user: String, val password: String) {
        init {
            require(port in 1024..65535)
            require(user.matches(Regex("[A-Za-z0-9_-]{1,64}")) && password.matches(Regex("[A-Za-z0-9_-]{8,128}")))
        }
        fun environmentUrl() = "http://$user:$password@127.0.0.1:$port"
        override fun toString() = "LocalProxy(127.0.0.1:$port)"
    }

    fun onNetwork(network: Network, url: String, json: ByteArray, userAgent: String): Reply =
        submit(url, json, userAgent, network::getAllByName, network.socketFactory)

    fun onLocalProxy(proxy: LocalProxy, allowedHost: String, url: String, json: ByteArray, userAgent: String): Reply =
        proxyRequest(proxy, allowedHost, url, userAgent, "POST", json)

    fun getOnLocalProxy(proxy: LocalProxy, allowedHost: String, url: String, userAgent: String, authorization: String): Reply =
        proxyRequest(proxy, allowedHost, url, userAgent, "GET", authorization=authorization)

    fun headOnLocalProxy(proxy: LocalProxy, allowedHost: String, url: String, userAgent: String): Reply =
        proxyRequest(proxy, allowedHost, url, userAgent, "HEAD")

    internal fun submit(url: String, json: ByteArray, userAgent: String,
                        resolve: (String) -> Array<InetAddress>, socketFactory: SocketFactory): Reply {
        require(json.size in 1..16384) { "Недопустимый размер запроса" }
        val target = requireNotNull(SafeHttp.parse(url, true)) { "Требуется HTTPS" }
        require(target.ref == null) { "Фрагмент адреса запрещён" }
        val addresses = try { AddressGuard.resolveAll(target.host,false,resolve) }
            catch(e:java.io.IOException) { throw Failure(Phase.DNS,false,e) }
        val request = Request.Builder().url(target.toString()).post(oneShot(json)).header("Accept","application/json")
            .header("User-Agent", userAgent).build()
        return execute(request,addresses,socketFactory,null)
    }

    private fun proxyRequest(proxy: LocalProxy, allowedHost: String, url: String, userAgent: String,
                             method: String, json: ByteArray? = null, authorization: String? = null): Reply {
        val target = requireNotNull(SafeHttp.parse(url,true)) { "Требуется HTTPS" }
        require(target.host.equals(allowedHost,true) && target.port in listOf(-1,443) && target.ref == null) { "Адрес вне выбранного маршрута регистрации" }
        val builder = Request.Builder().url(target.toString()).header("Accept","application/json")
            .header("User-Agent",userAgent)
        if (method == "POST") builder.post(oneShot(requireNotNull(json))) else builder.method(method,null)
        if (authorization != null) {
            require(authorization.length<=4200 && authorization.none(Char::isISOControl))
            builder.header("Authorization",authorization)
        }
        // A numeric loopback proxy is explicit; the target DNS goes through the
        // CONNECT route. Do not resolve the endpoint on the physical network.
        return execute(builder.build(),emptyList(),SocketFactory.getDefault(),proxy)
    }

    private fun oneShot(json: ByteArray): RequestBody {
        require(json.size in 1..16384) { "Недопустимый размер запроса" }
        return object : RequestBody() {
            override fun contentType(): MediaType = "application/json; charset=UTF-8".toMediaType()
            override fun contentLength(): Long = json.size.toLong()
            override fun isOneShot() = true
            override fun writeTo(sink: BufferedSink) { sink.write(json) }
        }
    }

    private fun execute(request: Request, addresses: List<InetAddress>, socketFactory: SocketFactory,
                        localProxy: LocalProxy?): Reply {
        val state = java.util.concurrent.atomic.AtomicReference(Phase.TCP)
        val sent = java.util.concurrent.atomic.AtomicBoolean(false)
        val events = object: EventListener() {
            override fun connectStart(call: Call, inetSocketAddress: InetSocketAddress, proxy: Proxy) { state.set(Phase.TCP) }
            override fun secureConnectStart(call:Call) { state.set(Phase.TLS) }
            override fun requestHeadersStart(call:Call) { sent.set(true);state.set(Phase.SEND) }
            override fun responseHeadersStart(call:Call) { state.set(Phase.RESPONSE) }
        }
        val host = request.url.host
        val builder = OkHttpClient.Builder().dns(object : Dns {
            override fun lookup(hostname: String): List<InetAddress> =
                if (localProxy == null && hostname.equals(host,true)) addresses
                else if (localProxy != null && hostname == "127.0.0.1") listOf(InetAddress.getByAddress(byteArrayOf(127,0,0,1)))
                else throw UnknownHostException("Unexpected DNS lookup")
        }).eventListener(events).socketFactory(socketFactory).followRedirects(false)
            .followSslRedirects(false).retryOnConnectionFailure(false)
            .connectionPool(ConnectionPool(0,1,TimeUnit.SECONDS)).connectTimeout(8,TimeUnit.SECONDS)
            .readTimeout(10,TimeUnit.SECONDS).callTimeout(22,TimeUnit.SECONDS)
        if (localProxy == null) builder.proxy(Proxy.NO_PROXY)
        else {
            val loopback = InetAddress.getByAddress(byteArrayOf(127,0,0,1))
            builder.proxy(Proxy(Proxy.Type.HTTP,InetSocketAddress(loopback,localProxy.port)))
                .proxyAuthenticator { _, response ->
                    if (response.request.header("Proxy-Authorization") != null) null
                    else response.request.newBuilder()
                        .header("Proxy-Authorization",Credentials.basic(localProxy.user,localProxy.password)).build()
                }
        }
        val client = builder.build()
        return try { client.newCall(request).execute().use { response ->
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
        } } catch(e:java.io.IOException) { throw Failure(state.get(),sent.get(),e) }
        catch(e:IllegalArgumentException) { throw Failure(state.get(),sent.get(),e) }
        finally { client.connectionPool.evictAll(); client.dispatcher.executorService.shutdown() }
    }
}
