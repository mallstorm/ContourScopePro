package ms.contour.scope.network

import java.io.ByteArrayInputStream
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.URL
import org.junit.Assert.assertEquals
import org.junit.Test

class SafeHttpTest {
    private class Fake(url: URL, val code: Int, val body: String = "", val location: String? = null) : HttpURLConnection(url) {
        override fun connect() {}
        override fun disconnect() {}
        override fun usingProxy() = false
        override fun getResponseCode() = code
        override fun getHeaderField(name: String?) = if (name == "Location") location else null
        override fun getInputStream() = ByteArrayInputStream(body.toByteArray())
        override fun getContentType() = "text/plain"
    }

    private val dns = mapOf("public.test" to "93.184.216.34", "lan.test" to "192.168.1.1", "sub_domain.public.test" to "93.184.216.34")
    private fun client(pages: (URL) -> Pair<Int, String>) = SafeHttp(
        resolver = { arrayOf(InetAddress.getByName(dns[it] ?: it)) },
        open = { url -> pages(url).let { (code, value) -> Fake(url, code, value, value.takeIf { code in 300..399 }) } })

    private fun request(url: String, user: Boolean = false) = SafeHttp.Request(url, user, maxBytes = 8, maxRedirects = 2)

    @Test fun readsBody() = assertEquals("ok", String(client { 200 to "ok" }.get(request("https://public.test/")).body))

    @Test fun publicSourceCannotReachLan() =
        assertEquals(SafeHttp.Failure.BLOCKED, client { 200 to "x" }.get(request("https://lan.test/")).failure)

    @Test fun redirectToLoopbackIsBlockedEvenForUserAddress() = assertEquals(SafeHttp.Failure.BLOCKED,
        client { if (it.host == "public.test") 302 to "https://127.0.0.1/" else 200 to "x" }.get(request("https://public.test/", true)).failure)

    @Test fun userMayOpenOwnLan() = assertEquals(SafeHttp.Failure.NONE, client { 200 to "x" }.get(request("http://lan.test/", true)).failure)

    @Test fun redirectLoopIsLimited() = assertEquals(SafeHttp.Failure.TOO_MANY_REDIRECTS,
        client { 302 to "https://public.test/again" }.get(request("https://public.test/")).failure)

    @Test fun sizeLimit() {
        val http = client { 200 to "0123456789" }
        assertEquals(SafeHttp.Failure.TOO_LARGE, http.get(request("https://public.test/")).failure)
        assertEquals("01234567", String(http.get(request("https://public.test/").copy(truncate = true)).body))
    }

    @Test(expected = InterruptedException::class) fun cancel() {
        client { 200 to "x" }.get(request("https://public.test/")) { true }
    }

    @Test fun badSchemeAndUserInfo() {
        assertEquals(SafeHttp.Failure.BAD_URL, client { 200 to "x" }.get(request("file:///etc/passwd")).failure)
        assertEquals(SafeHttp.Failure.BAD_URL, client { 200 to "x" }.get(request("https://a:b@public.test/")).failure)
    }

    @Test fun lenientUrlsFromPublicSourcesAreAccepted() {
        for (u in listOf("https://sub_domain.public.test/a", "https://public.test/list?x=a|b", "https://public.test/p{1}/q r",
            "https://пример.рф/sub", "https://public.test:8443/x"))
            assertEquals(u, true, SafeHttp.validUrl(u, true))
    }

    @Test fun badUrlsAreRejected() {
        for (u in listOf("file:///etc/passwd", "ftp://public.test/", "https://user:pw@public.test/", "https:///x", "not a url", ""))
            assertEquals(u, false, SafeHttp.validUrl(u, false))
        assertEquals(false, SafeHttp.validUrl("http://public.test/", true))
    }

    @Test fun underscoreHostIsFetched() =
        assertEquals("ok", String(client { 200 to "ok" }.get(request("https://sub_domain.public.test/x")).body))

    @Test fun httpsToHttpRedirectIsRefused() {
        var hits = 0
        val r = client { hits++; if (it.protocol == "https") 302 to "http://public.test/plain" else 200 to "secret" }
            .get(request("https://public.test/"))
        assertEquals(SafeHttp.Failure.INSECURE_REDIRECT, r.failure)
        assertEquals(1, hits)
    }

    @Test fun httpsToHttpsRedirectWithUnencodedLocationWorks() =
        assertEquals("ok", String(client { if (it.path == "/a") 302 to "https://public.test/b|c" else 200 to "ok" }.get(request("https://public.test/a")).body))

    @Test fun relativeRedirectWorks() =
        assertEquals("ok", String(client { if (it.path == "/a") 302 to "/b" else 200 to "ok" }.get(request("https://public.test/a")).body))

    @Test fun conditional304DoesNotRequireLocation() {
        val http = SafeHttp(resolver = { arrayOf(InetAddress.getByName("93.184.216.34")) }, open = { url ->
            object : HttpURLConnection(url) {
                override fun connect() {}
                override fun disconnect() {}
                override fun usingProxy() = false
                override fun getResponseCode(): Int { assertEquals("\"old\"", getRequestProperty("If-None-Match")); return 304 }
                override fun getHeaderField(name: String?) = if (name == "ETag") "\"old\"" else null
            }
        })
        val r = http.get(request("https://public.test/").copy(ifNoneMatch = "\"old\""))
        assertEquals(true, r.ok)
        assertEquals(304, r.status)
        assertEquals("\"old\"", r.etag)
        assertEquals(0, r.body.size)
        assertEquals(SafeHttp.Failure.HTTP, client { 304 to "" }.get(request("https://public.test/")).failure)
    }

    @Test fun conditionalHeadersAreNotForwardedAcrossRedirect() {
        val opened = mutableListOf<Fake>()
        val http = SafeHttp(resolver = { arrayOf(InetAddress.getByName("93.184.216.34")) }, open = { url ->
            Fake(url, if (url.path == "/a") 302 else 200, "ok", if (url.path == "/a") "/b" else null).also(opened::add)
        })
        assertEquals(true, http.get(request("https://public.test/a").copy(ifNoneMatch = "tag")).ok)
        assertEquals("tag", opened[0].getRequestProperty("If-None-Match"))
        assertEquals(null, opened[1].getRequestProperty("If-None-Match"))
    }


    @Test fun credentialHeadersNeverCrossOriginEvenWhenServerRedirects() {
        val opened=mutableListOf<Fake>()
        val http=SafeHttp(resolver={arrayOf(InetAddress.getByName("93.184.216.34"))},open={url->
            Fake(url,if(url.host=="public.test")302 else 200,"ok",if(url.host=="public.test")"https://other.test/x" else null).also(opened::add)
        })
        val headers=mapOf("Authorization" to "Bearer fixture","Cookie" to "fixture=secret","X-API-Key" to "fixture",
            "Referer" to "https://public.test/?token=fixture","User-Agent" to "owned-test","Host" to "evil.test")
        assertEquals(true,http.get(request("https://public.test/").copy(headers=headers)).ok)
        assertEquals("Bearer fixture",opened[0].getRequestProperty("Authorization"))
        assertEquals(null,opened[0].getRequestProperty("Host"))
        for(key in listOf("Authorization","Cookie","X-API-Key","Referer"))assertEquals(null,opened[1].getRequestProperty(key))
        assertEquals("owned-test",opened[1].getRequestProperty("User-Agent"))
    }

    @Test(timeout=10000) fun realTransportConnectsOnlyToResolvedAddressWithOriginalHost() {
        val loop=InetAddress.getByName("127.0.0.1")
        val resolverCalls=java.util.concurrent.atomic.AtomicInteger()
        java.net.ServerSocket(0,1,loop).use{server->
            server.soTimeout=4000
            val worker=java.util.concurrent.Executors.newSingleThreadExecutor()
            try{
                val received=worker.submit<String>{
                    server.accept().use{socket->
                        socket.soTimeout=3000
                        val input=socket.getInputStream().bufferedReader()
                        assertEquals("GET /owned HTTP/1.1",input.readLine())
                        var host=""
                        while(true){val line=input.readLine()?:break;if(line.isEmpty())break;if(line.startsWith("Host:",true))host=line.substringAfter(':').trim()}
                        socket.getOutputStream().write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok".toByteArray())
                        socket.getOutputStream().flush();host
                    }
                }
                val http=SafeHttp(resolver={name->assertEquals("owned.invalid",name);assertEquals(1,resolverCalls.incrementAndGet());arrayOf(loop)})
                // Test owns the deliberately chosen private destination. No DNS or remote endpoint is contacted.
                val response=http.get(request("http://owned.invalid:${server.localPort}/owned",true))
                assertEquals(true,response.ok);assertEquals("ok",String(response.body))
                assertEquals("owned.invalid:${server.localPort}",received.get(4,java.util.concurrent.TimeUnit.SECONDS))
                assertEquals(1,resolverCalls.get())
            }finally{worker.shutdownNow()}
        }
    }

}
