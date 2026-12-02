package ms.contour.scope.vpn

import java.io.File
import java.io.RandomAccessFile

/**
 * Индекс журнала ключей TLS (формат NSS): запоминает случайные числа ClientHello, для которых есть ключи.
 * Журнал читается с места, где закончили в прошлый раз; ключей в памяти не хранится, только 32-байтные метки.
 */
object TlsKeyIndex {
    private const val CHUNK = 4 * 1024 * 1024
    private val randoms = HashSet<String>()
    private var offset = 0L
    private var tail = ""

    /** Случайное число из строки журнала или null, если строка не про ключ. */
    fun parseLine(line: String): String? {
        val parts = line.trim().split(' ')
        if (parts.size != 3) return null
        val label = parts[0]
        if (label.isEmpty() || !label.all { it in 'A'..'Z' || it == '_' || it in '0'..'9' }) return null
        val random = parts[1].lowercase()
        return if (random.length == 64 && random.all { it in '0'..'9' || it in 'a'..'f' }) random else null
    }

    @Synchronized fun poll(file: File?) {
        try {
            if (file == null || !file.isFile) return
            if (file.length() < offset) reset()
            if (file.length() == offset) return
            val bytes = RandomAccessFile(file, "r").use { f ->
                f.seek(offset)
                ByteArray(minOf(CHUNK.toLong(), f.length() - offset).toInt()).also { f.readFully(it) }
            }
            offset += bytes.size
            feed(String(bytes, Charsets.ISO_8859_1))
        } catch (_: Exception) { }
    }

    /** Разбирает очередной кусок текста; неполная последняя строка ждёт продолжения. */
    @Synchronized fun feed(text: String) {
        val all = tail + text
        val lines = all.split('\n')
        tail = lines.last()
        for (i in 0 until lines.size - 1) parseLine(lines[i])?.let { randoms.add(it) }
    }

    @Synchronized fun has(random: String): Boolean = random.isNotEmpty() && random in randoms
    @Synchronized fun sessions(): Int = randoms.size
    @Synchronized fun reset() { randoms.clear(); offset = 0L; tail = "" }
}

/** Что с расшифровкой конкретного соединения. */
enum class TlsDecryption { DECRYPTED, WAITING, QUIC, ECH_NO_KEY, NO_KEY, OFF }

object TlsDecryptionStatus {
    /** Сколько ждём ключ после ClientHello: Xray пишет его после рукопожатия. */
    const val WAIT_MS = 4_000L

    fun of(h: TlsHandshake, keyed: Boolean, mitmOn: Boolean, now: Long): TlsDecryption = when {
        h.transport.contains("QUIC", true) -> TlsDecryption.QUIC
        keyed -> TlsDecryption.DECRYPTED
        !mitmOn -> TlsDecryption.OFF
        now - h.timestamp < WAIT_MS -> TlsDecryption.WAITING
        h.fingerprint.echOffered -> TlsDecryption.ECH_NO_KEY
        else -> TlsDecryption.NO_KEY
    }

    fun label(s: TlsDecryption) = when (s) {
        TlsDecryption.DECRYPTED -> "расшифровано"
        TlsDecryption.WAITING -> "ждём ключ…"
        TlsDecryption.QUIC -> "QUIC: не берём"
        TlsDecryption.ECH_NO_KEY -> "ECH: нет ключа"
        TlsDecryption.NO_KEY -> "нет ключа"
        TlsDecryption.OFF -> "расшифровка выкл"
    }

    /** Подсказки по результатам: что мешает расшифровке и что сделать. Пустой список — всё в порядке. */
    fun advice(statuses: List<TlsDecryption>, mitmOn: Boolean, recording: Boolean, caInstalled: Boolean, keyBytes: Long): List<String> {
        val out = ArrayList<String>()
        if (recording && !mitmOn) out += "Запись идёт без расшифровки: в файле не будет ключей, имя останется без «-tls». Включите «Расшифровку» в карточке и нажмите «Применить»."
        if (mitmOn && !caInstalled) out += "Сертификат «Контур» не установлен как пользовательский: браузер покажет ошибки сертификата."
        val tcp = statuses.count { it != TlsDecryption.QUIC && it != TlsDecryption.WAITING }
        if (mitmOn && recording && keyBytes == 0L && tcp >= 3 && statuses.none { it == TlsDecryption.DECRYPTED })
            out += "Ключей пока нет, хотя расшифровка включена. Проверьте, что она включена в карточке нужного приложения и применена."
        val ech = statuses.count { it == TlsDecryption.ECH_NO_KEY }
        if (ech > 0) out += "Соединений с ECH без ключей: $ech. Chrome шифрует имя сайта и может не принимать подмену сертификата: chrome://flags → Encrypted Client Hello → Disabled."
        val quic = statuses.count { it == TlsDecryption.QUIC }
        if (quic > 0) out += "Соединений QUIC: $quic. Их содержимое не расшифровывается; в карточке с расшифровкой QUIC обычно блокируется."
        return out
    }
}
