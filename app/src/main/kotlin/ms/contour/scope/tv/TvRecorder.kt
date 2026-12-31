package ms.contour.scope.tv

import android.content.Context
import android.os.Environment
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import ms.contour.scope.uce.RoutedArea
import ms.contour.scope.uce.ToolRoutes
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.RandomAccessFile
import java.net.HttpURLConnection
import java.net.URL
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean
import ms.contour.scope.core.TaskCenter

/** Records clear MPEG-TS without transcoding. An interrupted capture is never published as a complete recording. */
object TvRecorder {
    var recording by mutableStateOf(false)
    var channelId by mutableStateOf("")
    var channelName by mutableStateOf("")
    var startedAt by mutableStateOf(0L)
    var bytesWritten by mutableStateOf(0L)
    var filePath by mutableStateOf("")
    var error by mutableStateOf("")
    var finished by mutableStateOf(false)

    @Volatile private var stopRequested = AtomicBoolean(false)
    @Volatile private var activePath: String? = null
    @Volatile private var taskId = 0L

    fun outputDir(context: Context): File {
        val base = context.getExternalFilesDir(Environment.DIRECTORY_MOVIES) ?: context.filesDir
        return File(base, "Записи ТВ").apply { mkdirs() }
    }

    fun isProtectedFile(file: File): Boolean = file.name.endsWith(".recording") || activePath == file.absolutePath
    fun isPartial(file: File): Boolean = file.name.endsWith(".partial.ts")

    fun recordings(context: Context): List<File> = outputDir(context).listFiles()
        ?.filter { it.isFile && it.name.endsWith(".ts", ignoreCase = true) && !isProtectedFile(it) }
        ?.sortedByDescending { it.lastModified() }.orEmpty()

    @Synchronized
    fun start(context: Context, channel: Channel, udpxyBase: String, durationMinutes: Int, userAgent: String = "", referrer: String = "") {
        if (recording) return
        channelId = channel.id
        channelName = channel.name
        finished = false
        bytesWritten = 0
        filePath = ""
        error = ""
        val target = Playlist.playbackUrl(udpxyBase, channel.url)
        if (!(target.startsWith("http://", true) || target.startsWith("https://", true))) {
            error = "Запись доступна только для MPEG-TS потоков по HTTP(S)"
            finished = true
            return
        }
        val ua = userAgent.ifBlank { channel.userAgent }
        val ref = referrer.ifBlank { channel.referrer }
        val name = sanitize(channel.name).ifBlank { "Канал" } + "_" + SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val spool = try {
            File.createTempFile("${name}_", ".recording", outputDir(context))
        } catch (_: IOException) {
            error = "Не удалось создать файл записи. Проверьте доступное место."
            finished = true
            return
        }

        startedAt = System.currentTimeMillis()
        filePath = spool.absolutePath
        activePath = spool.absolutePath
        recording = true
        stopRequested = AtomicBoolean(false)
        val stopFlag = stopRequested
        val id = TaskCenter.start(TaskCenter.Kind.TV_RECORD,"Запись ТВ",channel.name.take(80)) { stopFlag.set(true) }
        taskId = id
        val endNanos = if (durationMinutes > 0) System.nanoTime() + durationMinutes.coerceAtMost(1440) * 60_000_000_000L else null
        val done = { stopFlag.get() || (endNanos != null && System.nanoTime() - endNanos >= 0) }

        TvRecordService.start(context)
        Thread({
            var failure = error.takeIf { it.isNotBlank() }
            try {
                if (failure == null && !done()) FileOutputStream(spool).use { out ->
                    val initial = open(target, ua, ref)
                    val hls = try {
                        BufferedInputStream(initial.inputStream).use inputScope@ { input ->
                            input.mark(4096)
                            val prefix = ByteArray(TsRecordingFormat.PACKET * 3)
                            var size = 0
                            while (size < prefix.size && !done()) {
                                val n = input.read(prefix, size, prefix.size - size)
                                if (n < 0) break
                                size += n
                            }
                            if (done()) return@inputScope null
                            if (size == 0) throw TvRecordingException("Источник не передал данные")
                            input.reset()
                            if (TsRecordingFormat.isPlaylist(String(prefix, 0, size, Charsets.UTF_8))) {
                                Body(initial.url.toString(), readBody(initial, input, MAX_PLAYLIST, done))
                            } else {
                                if (!TsRecordingFormat.completeTs(prefix, size - size % TsRecordingFormat.PACKET))
                                    throw TvRecordingException("Поддерживается только MPEG-TS; источник вернул другой формат")
                                recordDirect(input, out, initial.contentLengthLong, done)
                                null
                            }
                        }
                    } finally { initial.disconnect() }
                    if (hls != null && !done()) recordHls(hls, ua, ref, out, done)
                }
            } catch (e: Exception) {
                if (!done() || e is TvRecordingException) {
                    failure = (e as? TvRecordingException)?.message ?: "Не удалось продолжить запись: проверьте сеть и свободное место"
                }
            }
            if (bytesWritten == 0L) {
                spool.delete()
                filePath = ""
                error = failure ?: if (stopFlag.get()) "Запись остановлена до получения данных" else "Источник не передал видеоданные"
            } else {
                val finalName = spool.name.removeSuffix(".recording") + if (failure == null) ".ts" else ".partial.ts"
                val finalFile = File(spool.parentFile, finalName)
                val aligned = if (spool.length() == bytesWritten) true else runCatching {
                    if (spool.length() < bytesWritten) false
                    else { RandomAccessFile(spool, "rw").use { it.setLength(bytesWritten) }; true }
                }.getOrDefault(false)
                if (aligned && spool.renameTo(finalFile)) {
                    filePath = finalFile.absolutePath
                    error = if (failure == null) "" else "Сохранена неполная запись. $failure"
                } else {
                    error = "Не удалось завершить сохранение. Данные остались во временном файле."
                }
            }
            synchronized(this) {
                activePath = null
                recording = false
                finished = true
                if(taskId==id) taskId=0L
                TaskCenter.finish(id,when {
                    error.isNotEmpty() && !stopFlag.get() -> TaskCenter.State.FAILED
                    stopFlag.get() -> TaskCenter.State.CANCELLED
                    else -> TaskCenter.State.DONE
                },if(bytesWritten>0) "Сохранено ${bytesWritten/1024} КБ" else "Запись не получена")
            }
        }, "ContourScope-TvRecord").start()
    }

    fun stop(context: Context? = null) {
        val id = taskId
        if(id>0) TaskCenter.cancel(id) else stopRequested.set(true)
        if (context != null) TvRecordService.stop(context)
    }

    fun delete(file: File): Boolean = !isProtectedFile(file) && try { file.delete() } catch (_: Exception) { false }

    private fun sanitize(name: String): String = name.map { if (it.isLetterOrDigit() || it == ' ' || it == '-') it else '_' }
        .joinToString("").trim().take(60)

    private fun recordDirect(input: InputStream, out: FileOutputStream, expectedBytes: Long, done: () -> Boolean) {
        val packet = TsRecordingFormat.PACKET
        val buf = ByteArray(packet * 176)
        var remainder = 0
        while (!done()) {
            val n = input.read(buf, remainder, buf.size - remainder)
            if (n < 0) {
                if (remainder > 0) throw TvRecordingException("Поток оборвался посреди MPEG-TS пакета")
                if (expectedBytes >= 0 && bytesWritten != expectedBytes) throw TvRecordingException("Источник завершил поток раньше ожидаемого размера")
                return
            }
            if (done()) return
            val buffered = remainder + n
            val aligned = buffered - buffered % packet
            if (aligned > 0) {
                if (!TsRecordingFormat.completeTs(buf, aligned)) throw TvRecordingException("Повреждённый MPEG-TS поток")
                out.write(buf, 0, aligned)
                bytesWritten += aligned
                if(bytesWritten/(1024*1024) != (bytesWritten-aligned)/(1024*1024)) TaskCenter.progress(taskId,-1f,"Записано ${bytesWritten/1024} КБ")
            }
            remainder = buffered - aligned
            if (remainder > 0) buf.copyInto(buf, 0, aligned, buffered)
        }
    }

    private fun recordHls(first: Body, ua: String, ref: String, out: FileOutputStream, done: () -> Boolean) {
        var current = first
        var text = String(current.bytes, Charsets.UTF_8)
        TsRecordingFormat.checkMaster(text)
        val variants = StreamChecker.parseMaster(text, current.url)
        if (variants.isNotEmpty()) {
            val selected = variants.maxByOrNull { it.bandwidth } ?: return
            current = fetch(selected.url, ua, ref, MAX_PLAYLIST, done)
            text = String(current.bytes, Charsets.UTF_8)
        }
        val reloadUrl = current.url
        var next: Long? = null
        var emptyPolls = 0
        while (!done()) {
            val playlist = TsRecordingFormat.media(text)
            val from = TsRecordingFormat.firstUnrecorded(playlist, next)
            if (from >= playlist.segments.size) {
                if (++emptyPolls >= 20 && !playlist.ended) throw TvRecordingException("Прямой эфир перестал обновляться")
            } else emptyPolls = 0

            for (i in from until playlist.segments.size) {
                if (done()) return
                val segmentUrl = URL(URL(current.url), playlist.segments[i]).toString()
                val segment = fetch(segmentUrl, ua, ref, MAX_SEGMENT, done).bytes
                if (done()) return
                if (!TsRecordingFormat.completeTs(segment)) throw TvRecordingException("HLS-сегмент не является полным MPEG-TS")
                out.write(segment)
                bytesWritten += segment.size
                TaskCenter.progress(taskId,-1f,"Записано ${bytesWritten/1024} КБ")
                next = playlist.sequence + i + 1
            }
            if (playlist.ended || done()) return
            repeat(4) { if (done()) return; Thread.sleep(1000) }
            if (done()) return
            current = fetch(reloadUrl, ua, ref, MAX_PLAYLIST, done)
            text = String(current.bytes, Charsets.UTF_8)
        }
    }

    private data class Body(val url: String, val bytes: ByteArray)

    private fun fetch(url: String, ua: String, ref: String, maxBytes: Int, done: () -> Boolean): Body {
        val connection = open(url, ua, ref)
        try {
            return connection.inputStream.use { Body(connection.url.toString(), readBody(connection, it, maxBytes, done)) }
        } finally { connection.disconnect() }
    }

    private fun readBody(connection: HttpURLConnection, stream: InputStream, maxBytes: Int, done: () -> Boolean): ByteArray {
        val expected = connection.contentLengthLong
        if (expected > maxBytes) throw TvRecordingException("Плейлист или сегмент превышает лимит записи")
        val out = ByteArrayOutputStream()
        val buf = ByteArray(16384)
        while (!done()) {
            val n = stream.read(buf, 0, minOf(buf.size, maxBytes - out.size() + 1))
            if (n < 0) break
            if (out.size() + n > maxBytes) throw TvRecordingException("Плейлист или сегмент превышает лимит записи")
            out.write(buf, 0, n)
        }
        if (!done() && expected >= 0 && expected != out.size().toLong())
            throw TvRecordingException("Плейлист или сегмент скачан не полностью")
        return out.toByteArray()
    }

    private fun open(url: String, ua: String, ref: String): HttpURLConnection {
        var current = URL(url)
        for (i in 0 until 5) {
            if (current.protocol !in setOf("http", "https")) throw TvRecordingException("Адрес записи не HTTP(S)")
            val c = ToolRoutes.open(RoutedArea.TV, current) as HttpURLConnection
            var keep = false
            try {
                c.connectTimeout = 8000
                c.readTimeout = 8000
                c.instanceFollowRedirects = false
                c.setRequestProperty("Accept-Encoding", "identity")
                c.setRequestProperty("User-Agent", ua.ifBlank { StreamChecker.DEFAULT_UA })
                if (ref.isNotBlank()) c.setRequestProperty("Referer", ref)
                val code = c.responseCode
                if (code in setOf(301, 302, 303, 307, 308)) {
                    val location = c.getHeaderField("Location") ?: throw TvRecordingException("Переадресация без адреса")
                    val next = URL(current, location)
                    if (current.protocol == "https" && next.protocol != "https")
                        throw TvRecordingException("Переадресация с HTTPS на незащищённый адрес")
                    current = next
                    continue
                }
                if (code != 200) throw TvRecordingException("Источник записи ответил HTTP $code")
                if (!c.contentEncoding.isNullOrBlank() && !c.contentEncoding.equals("identity", ignoreCase = true))
                    throw TvRecordingException("Источник вернул неподдерживаемое кодирование HTTP")
                keep = true
                return c
            } finally { if (!keep) c.disconnect() }
        }
        throw TvRecordingException("Слишком много переадресаций")
    }

    private const val MAX_PLAYLIST = 2_000_000
    private const val MAX_SEGMENT = 8_000_000
}
