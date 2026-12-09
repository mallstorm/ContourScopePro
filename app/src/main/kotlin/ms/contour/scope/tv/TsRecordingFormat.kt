package ms.contour.scope.tv

import java.io.IOException

internal class TvRecordingException(message: String) : IOException(message)

internal object TsRecordingFormat {
    const val PACKET = 188
    private const val SYNC = 0x47.toByte()

    data class MediaPlaylist(val sequence: Long, val segments: List<String>, val ended: Boolean)

    private fun lines(text: String): List<String> = text.removePrefix("\uFEFF").lineSequence()
        .map(String::trim).filter(String::isNotEmpty).toList()

    fun isPlaylist(text: String): Boolean = text.removePrefix("\uFEFF").lineSequence()
        .firstOrNull { it.isNotBlank() }?.trim() == "#EXTM3U"

    fun checkMaster(text: String) {
        lines(text).forEach { line ->
            if (line.startsWith("#EXT-X-MEDIA:") && Regex("(?:^|,)TYPE=AUDIO(?:,|$)").containsMatchIn(line.substringAfter(':')) &&
                Regex("(?:^|,)URI=").containsMatchIn(line.substringAfter(':')))
                throw TvRecordingException("HLS с отдельной звуковой дорожкой не поддерживается для записи")
            if (line.startsWith("#EXT-X-SESSION-KEY:") && !clearKey(line))
                throw TvRecordingException("Запись защищённого HLS не поддерживается")
        }
    }

    fun media(text: String): MediaPlaylist {
        val ls = lines(text)
        if (ls.firstOrNull() != "#EXTM3U") throw TvRecordingException("Источник вернул не HLS-плейлист")
        var sequence = 0L
        var hasSequence = false
        var hasDuration = false
        var ended = false
        val segments = mutableListOf<String>()
        for (line in ls.drop(1)) {
            if (line == "#EXT-X-ENDLIST") ended = true
            else if (line == "#EXT-X-DISCONTINUITY" ||
                line.startsWith("#EXT-X-DISCONTINUITY-SEQUENCE:") && line.substringAfter(':').trim() != "0")
                throw TvRecordingException("HLS со сменой формата или временной шкалы не поддерживается для записи")
            else if (line == "#EXT-X-GAP" || line.startsWith("#EXT-X-SKIP:"))
                throw TvRecordingException("HLS-плейлист сообщает о пропущенных сегментах")
            else if (line.startsWith("#EXT-X-MAP:") || line.startsWith("#EXT-X-BYTERANGE:"))
                throw TvRecordingException("Записывается только HLS с отдельными MPEG-TS сегментами, без fMP4 и диапазонов байтов")
            else if ((line.startsWith("#EXT-X-KEY:") || line.startsWith("#EXT-X-SESSION-KEY:")) && !clearKey(line))
                throw TvRecordingException("Запись защищённого HLS не поддерживается")
            else if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:")) {
                if (hasSequence || segments.isNotEmpty()) throw TvRecordingException("Некорректная нумерация сегментов HLS")
                sequence = line.substringAfter(':').trim().toLongOrNull()?.takeIf { it >= 0 }
                    ?: throw TvRecordingException("Некорректная нумерация сегментов HLS")
                hasSequence = true
            } else if (line.startsWith("#EXTINF:")) {
                if (hasDuration) throw TvRecordingException("Сегмент HLS указан без адреса")
                hasDuration = true
            } else if (!line.startsWith('#')) {
                if (!hasDuration || ended) throw TvRecordingException("Некорректный список сегментов HLS")
                segments += line
                hasDuration = false
            }
        }
        if (hasDuration || segments.isEmpty() || sequence > Long.MAX_VALUE - segments.size)
            throw TvRecordingException("HLS-плейлист пуст, обрезан или содержит некорректные номера")
        return MediaPlaylist(sequence, segments, ended)
    }

    private fun clearKey(tag: String): Boolean = Regex("(?:^|,)METHOD=NONE(?:,|$)").containsMatchIn(tag.substringAfter(':'))

    fun completeTs(bytes: ByteArray, size: Int = bytes.size): Boolean =
        size >= PACKET && size <= bytes.size && size % PACKET == 0 && (0 until size step PACKET).all { bytes[it] == SYNC }

    /** Sequence numbers, not URLs: HLS servers may reuse names or rotate signed query parameters. */
    fun firstUnrecorded(playlist: MediaPlaylist, nextSequence: Long?): Int {
        if (nextSequence == null) return 0
        if (nextSequence < playlist.sequence) throw TvRecordingException("Часть HLS-сегментов исчезла из прямого эфира до скачивания")
        return (nextSequence - playlist.sequence).coerceAtMost(playlist.segments.size.toLong()).toInt()
    }
}
