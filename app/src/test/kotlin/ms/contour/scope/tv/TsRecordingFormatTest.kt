package ms.contour.scope.tv

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class TsRecordingFormatTest {
    private fun playlist(sequence: Long, vararg names: String, ended: Boolean = false) = buildString {
        appendLine("#EXTM3U")
        appendLine("#EXT-X-MEDIA-SEQUENCE:$sequence")
        for (name in names) {
            appendLine("#EXTINF:6,")
            appendLine(name)
        }
        if (ended) appendLine("#EXT-X-ENDLIST")
    }

    @Test fun advancesBySequenceRatherThanUrl() {
        val first = TsRecordingFormat.media(playlist(10, "a.ts", "b.ts"))
        val next = TsRecordingFormat.media(playlist(11, "b.ts?rotated=yes", "a.ts"))
        assertEquals(0, TsRecordingFormat.firstUnrecorded(first, null))
        assertEquals(1, TsRecordingFormat.firstUnrecorded(next, 12))
        assertEquals(listOf("a.ts"), next.segments.drop(TsRecordingFormat.firstUnrecorded(next, 12)))
    }

    @Test fun slidingGapIsNotSilentlyIgnored() {
        val parsed = TsRecordingFormat.media(playlist(20, "a.ts", ended = true))
        assertTrue(parsed.ended)
        assertThrows(TvRecordingException::class.java) { TsRecordingFormat.firstUnrecorded(parsed, 18) }
        assertEquals(1, TsRecordingFormat.firstUnrecorded(parsed, 21))
    }

    @Test fun rejectsCannotRecordWithoutChangingData() {
        val unsupported = listOf(
            "#EXT-X-KEY:METHOD=AES-128,URI=\"key\"",
            "#EXT-X-MAP:URI=\"init.mp4\"",
            "#EXT-X-BYTERANGE:188@0",
            "#EXT-X-GAP",
            "#EXT-X-DISCONTINUITY",
            "#EXT-X-SKIP:SKIPPED-SEGMENTS=2"
        )
        for (tag in unsupported) assertThrows(TvRecordingException::class.java) {
            TsRecordingFormat.media(playlist(1, "a.ts").replace("#EXTINF:6,", "$tag\n#EXTINF:6,"))
        }
        val clear = playlist(1, "clear.ts").replace("#EXTINF:6,", "#EXT-X-KEY:METHOD=NONE\n#EXTINF:6,")
        assertEquals(listOf("clear.ts"), TsRecordingFormat.media(clear).segments)
    }

    @Test fun rejectsBadSequenceAndSeparateAudio() {
        assertThrows(TvRecordingException::class.java) { TsRecordingFormat.media(playlist(Long.MAX_VALUE, "a.ts")) }
        assertThrows(TvRecordingException::class.java) { TsRecordingFormat.media("#EXTM3U\n#EXTINF:5,\n") }
        assertThrows(TvRecordingException::class.java) {
            TsRecordingFormat.checkMaster("#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"v\",URI=\"audio.m3u8\"")
        }
    }

    @Test fun rejectsCorruptionAndNonTsFiles() {
        val good = ByteArray(188 * 3).apply { for (i in indices step 188) this[i] = 0x47 }
        assertTrue(TsRecordingFormat.completeTs(good))
        assertFalse(TsRecordingFormat.completeTs(good.copyOf(good.size - 1)))
        assertFalse(TsRecordingFormat.completeTs(good.copyOf().apply { this[188] = 0 }))
        assertFalse(TsRecordingFormat.completeTs("<h1>Not authorized</h1>".toByteArray()))
        assertTrue(TsRecordingFormat.isPlaylist("\uFEFF#EXTM3U\r\n#EXTINF:4,"))
    }
}
