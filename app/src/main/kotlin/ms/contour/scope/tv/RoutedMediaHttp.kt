package ms.contour.scope.tv

import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.okhttp.OkHttpDataSource
import ms.contour.scope.uce.RoutedArea
import ms.contour.scope.uce.ToolRoutes
import okhttp3.Call
import okhttp3.OkHttpClient
import okhttp3.Request
import java.io.IOException
import java.net.Proxy
import java.util.concurrent.TimeUnit

/** HTTP requests in Media3 obey the same route as the TV checker, including manifest segments. */
@UnstableApi
internal object RoutedMediaHttp {
    private class Rejected(val reason: IOException)

    fun factory(connectMs: Long, readMs: Long, useTvRoute: () -> Boolean = { true }): OkHttpDataSource.Factory {
        val base = OkHttpClient.Builder()
            .connectTimeout(connectMs, TimeUnit.MILLISECONDS)
            .readTimeout(readMs, TimeUnit.MILLISECONDS)
            .addInterceptor { chain ->
                chain.request().tag(Rejected::class.java)?.let { throw it.reason }
                chain.proceed(chain.request())
            }.build()
        val perProxy = object : LinkedHashMap<Proxy, OkHttpClient>(8, .75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<Proxy, OkHttpClient>?) = size > 8
        }
        return OkHttpDataSource.Factory(object : Call.Factory {
            override fun newCall(request: Request): Call {
                if (!useTvRoute()) return base.newCall(request)
                val selected = try {
                    ToolRoutes.httpProxy(RoutedArea.TV, request.url.toUrl())
                } catch (e: IOException) {
                    return base.newCall(request.newBuilder().tag(Rejected::class.java, Rejected(e)).build())
                } ?: return base.newCall(request)
                val client = synchronized(perProxy) {
                    perProxy.getOrPut(selected) { base.newBuilder().proxy(selected).build() }
                }
                return client.newCall(request)
            }
        })
    }
}
