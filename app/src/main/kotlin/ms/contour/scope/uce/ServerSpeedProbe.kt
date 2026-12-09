package ms.contour.scope.uce

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runInterruptible
import ms.contour.scope.network.AddressGuard
import ms.contour.scope.vpn.session.VpnSessionManager
import java.net.Socket
import java.net.SocketTimeoutException
import java.nio.charset.StandardCharsets.US_ASCII
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import javax.net.ssl.SSLException

private const val TEST_HOST = "speed.cloudflare.com"
private const val SOCKET_TIMEOUT_MS = 4_000
private const val TOTAL_SECONDS = 20

/** One fixed, certificate-checked HTTPS transfer, only after an explicit tap. */
internal class ServerSpeedProbe(context: Context, private val engine: UceEngine) {
    private val app = context.applicationContext
    private val lock = Any()
    private var tracked: Socket? = null
    private val cancelled = AtomicBoolean()
    private val timedOut = AtomicBoolean()

    fun cancel() {
        cancelled.set(true)
        closeSocket()
    }

    private fun closeSocket() = synchronized(lock) {
        runCatching { tracked?.close() }
        tracked = null
    }

    private fun track(socket: Socket) = synchronized(lock) {
        if (cancelled.get() || timedOut.get() || Thread.currentThread().isInterrupted) {
            runCatching { socket.close() }
            throw SocketTimeoutException("Замер остановлен")
        }
        tracked = socket
    }

    suspend fun measure(id: Long): DownloadSample = runInterruptible(Dispatchers.IO) {
        if (!busy.compareAndSet(false, true)) throw SpeedProbeError("Другой замер скорости уже идёт")
        val watchdog = Executors.newSingleThreadScheduledExecutor { r -> Thread(r, "uce-speed-timeout").apply { isDaemon = true } }
        val timeout = watchdog.schedule({ timedOut.set(true); closeSocket() }, TOTAL_SECONDS.toLong(), TimeUnit.SECONDS)
        var local: EngineSocks? = null
        try {
            val server = engine.server(id) ?: throw SpeedProbeError("Сервер больше не найден")
            if (server.blocked || server.link.isBlank()) throw SpeedProbeError("Сервер недоступен для замера")
            if (engine.scanning) throw SpeedProbeError("Сначала завершите проверку очереди, чтобы она не влияла на замер")
            val plainUpstream: Upstream
            if (server.engine == Engine.NATIVE) {
                plainUpstream = Upstream.fromLink(server.link, AddressGuard.resolve(server.host, server.userProvided))
            } else {
                if (!engineSlotFree()) throw SpeedProbeError("Для замера этого профиля сначала выключите активный VPN или локальный прокси")
                AddressGuard.resolve(server.host, server.userProvided)
                val transport = EngineSocks(app, temporary = true).also { local = it }
                transport.start(server)
                if (!engineSlotFree()) throw SpeedProbeError("Подключение изменилось во время подготовки. Повторите замер")
                plainUpstream = Upstream(Protocol.SOCKS5, "127.0.0.1", transport.port)
            }

            val socket = ProxyClient.tunnel(plainUpstream, TEST_HOST, 443, SOCKET_TIMEOUT_MS, onSocket = ::track)
            socket.use {
                ProxyClient.tls(socket, TEST_HOST, 443).use { tls ->
                    tls.soTimeout = SOCKET_TIMEOUT_MS
                    val request = "GET /__down?bytes=$SPEED_SAMPLE_BYTES HTTP/1.1\r\nHost: $TEST_HOST\r\n" +
                        "Accept: application/octet-stream\r\nAccept-Encoding: identity\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                    tls.getOutputStream().apply { write(request.toByteArray(US_ASCII)); flush() }
                    val input = tls.getInputStream().buffered(8192)
                    requireSpeedResponse(ProxyClient.readHead(input), SPEED_SAMPLE_BYTES)
                    readDownloadSample(input, SPEED_SAMPLE_BYTES, deadlineReached = timedOut::get) {
                        if (cancelled.get() || Thread.currentThread().isInterrupted)
                            throw java.io.InterruptedIOException("Замер отменён")
                        if (engine.scanning || (local != null && !engineSlotFree()))
                            throw SpeedProbeError("Во время замера изменилась нагрузка или подключение. Повторите тест")
                    }
                }
            }
        } catch (e: SpeedProbeError) {
            throw e
        } catch (e: SSLException) {
            throw SpeedProbeError("Не удалось подтвердить HTTPS. Скорость не измерена")
        } catch (e: Exception) {
            if (Thread.currentThread().isInterrupted || cancelled.get()) throw e
            throw SpeedProbeError(if (timedOut.get() || e is SocketTimeoutException) "Сервер не ответил вовремя" else "Не удалось скачать тестовые данные через этот сервер")
        } finally {
            timeout.cancel(false)
            watchdog.shutdownNow()
            closeSocket()
            try { local?.stop() } finally { busy.set(false) }
        }
    }

    private fun engineSlotFree() = !engine.connectionActive && !VpnSessionManager.state.value.phase.occupies

    companion object { private val busy = AtomicBoolean() }
}
