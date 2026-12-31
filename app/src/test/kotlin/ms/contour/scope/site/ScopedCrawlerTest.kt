package ms.contour.scope.site

import android.app.Application
import ms.contour.scope.CrawlerEngine
import java.net.*
import java.io.IOException
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class ScopedCrawlerTest {
    @Test(timeout=10000) fun redirectToDifferentLocalServiceIsNeverContacted() {
        val loop=InetAddress.getByName("127.0.0.1")
        ServerSocket(0,1,loop).use{ first->
            ServerSocket(0,1,loop).use{ second->
                first.soTimeout=3000;second.soTimeout=350
                val worker=Executors.newSingleThreadExecutor()
                try{
                    val request=worker.submit{
                        first.accept().use{peer->
                            peer.soTimeout=3000
                            val reader=peer.getInputStream().bufferedReader()
                            while(true){val line=reader.readLine()?:break;if(line.isEmpty())break}
                            peer.getOutputStream().write("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:${second.localPort}/not-authorized\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
                            peer.getOutputStream().flush()
                        }
                    }
                    try{CrawlerEngine.openScoped(URL("http://127.0.0.1:${first.localPort}/"),3000,3000,"owned","","GET");fail("scope widened")}
                    catch(e:IOException){assertTrue(e.message.orEmpty().contains("пределы"))}
                    request.get(3,TimeUnit.SECONDS)
                    try{second.accept().close();fail("other service was contacted")}catch(_:SocketTimeoutException){}
                }finally{worker.shutdownNow()}
            }
        }
    }
}
