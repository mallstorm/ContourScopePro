package ms.contour.scope.ip

import android.net.DnsResolver
import android.os.Build
import android.os.CancellationSignal
import java.net.InetAddress
import java.util.concurrent.CompletableFuture
import java.util.concurrent.Executor
import java.util.concurrent.TimeUnit

/** The Android resolver returns the DNS response code; UnknownHostException alone is not NXDOMAIN. */
internal object DnsblLookup {
    data class Answer(val rcode: Int?, val addresses: List<String> = emptyList(), val error: String = "")
    fun query(name: String, timeoutMs: Long): Answer {
        if (Build.VERSION.SDK_INT >= 29) return Api29.query(name, timeoutMs)
        // On Android 8/9 the legacy resolver cannot distinguish NXDOMAIN from failure.
        return try { Answer(0, InetAddress.getAllByName(name).mapNotNull { it.hostAddress }) }
        catch (_: Exception) { Answer(null,error="DNS-код недоступен") }
    }

    @androidx.annotation.RequiresApi(29)
    private object Api29 {
        fun query(name: String, timeoutMs: Long): Answer {
            val signal = CancellationSignal()
            val response = CompletableFuture<Answer>()
            val direct = Executor { it.run() }
            return try {
                // Null Network retains Android's current default resolver and Private DNS policy.
                DnsResolver.getInstance().query(null, name, DnsResolver.TYPE_A, DnsResolver.FLAG_EMPTY, direct, signal,
                    object : DnsResolver.Callback<List<InetAddress>> {
                        override fun onAnswer(answer: List<InetAddress>, rcode: Int) {
                            response.complete(Answer(rcode,answer.mapNotNull { it.hostAddress }))
                        }
                        override fun onError(error: DnsResolver.DnsException) {
                            response.complete(Answer(null,error="Ошибка DNS"))
                        }
                    })
                response.get(timeoutMs.coerceAtLeast(1),TimeUnit.MILLISECONDS)
            } catch (_: java.util.concurrent.TimeoutException) { Answer(null,error="Таймаут DNS") }
            catch (_: InterruptedException) { Thread.currentThread().interrupt(); Answer(null,error="Отменено") }
            catch (_: Exception) { Answer(null,error="DNS недоступен") }
            finally { signal.cancel() }
        }
    }

    fun classify(zone: String, title: String, result: Answer): IpTools.BlacklistEntry {
        val answers = result.addresses
        val codes = answers.joinToString(", ")
        val rcode = result.rcode
        return when {
            rcode == 3 && answers.isEmpty() -> IpTools.BlacklistEntry(zone,title,false,"NXDOMAIN")
            rcode == 2 -> IpTools.BlacklistEntry(zone,title,null,"SERVFAIL")
            rcode == 5 -> IpTools.BlacklistEntry(zone,title,null,"REFUSED")
            rcode != 0 -> IpTools.BlacklistEntry(zone,title,null,result.error.ifBlank { "RCODE ${rcode ?: "неизвестен"}" })
            answers.any { it.startsWith("127.255.255.") } -> IpTools.BlacklistEntry(zone,title,null,"Запрос отклонён: $codes")
            answers.isNotEmpty() && answers.all { it.startsWith("127.") } -> IpTools.BlacklistEntry(zone,title,true,codes)
            else -> IpTools.BlacklistEntry(zone,title,null,if(answers.isEmpty()) "NOERROR без A-записи" else "Неожиданный ответ: $codes")
        }
    }
}
