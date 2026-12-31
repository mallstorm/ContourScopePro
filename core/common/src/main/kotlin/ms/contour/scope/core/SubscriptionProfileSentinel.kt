package ms.contour.scope.core

import java.net.URLDecoder
import java.text.Normalizer
import java.util.Locale

/** Provider status messages may masquerade as valid proxy links; never reject ordinary server-name substrings. */
object SubscriptionProfileSentinel {
    private val exact = setOf(
        "ошибка импорта ключа", "ошибка при импорте ключа", "ошибка импорта подписки",
        "ошибка импорта", "ошибка подписки", "подписка истекла", "срок действия подписки истек",
        "подписка не найдена", "ключ не найден", "ключ недействителен", "недействительный ключ",
        "ключ истек", "key import error", "error importing key", "subscription import error",
        "subscription expired", "expired subscription", "invalid subscription", "subscription error",
        "subscription not found", "invalid subscription key", "invalid key", "key expired"
    )
    private val weak = setOf("error", "invalid", "expired", "ошибка", "недействителен", "истек", "подписка", "ключ")
    private val encoded = Regex("%[0-9a-fA-F]{2}")
    private val separators = Regex("[^\\p{L}\\p{N}]+")
    private fun normalise(label: String): String {
        var value = label.take(1024)
        repeat(2) {
            if (encoded.containsMatchIn(value)) value = runCatching { URLDecoder.decode(value, "UTF-8") }.getOrDefault(value)
        }
        return Normalizer.normalize(value, Normalizer.Form.NFKC).lowercase(Locale.ROOT).replace('ё','е')
            .filterNot { Character.getType(it) == Character.FORMAT.toInt() }
            .replace(separators, " ").trim()
    }

    @JvmStatic fun isError(label: String, endpoint: String, protocol: String): Boolean {
        val name = normalise(label)
        if (name in exact) return true
        val host = endpoint.substringBeforeLast(':', endpoint).trim('[',']').trimEnd('.').lowercase(Locale.ROOT)
        val port = endpoint.substringAfterLast(':', "").toIntOrNull()
        // 0.com is not reserved: the observed VLESS endpoint is only a dummy with a status caption.
        val knownDummy = protocol.equals("VLESS", true) && host == "0.com" && port == 288
        val reservedDummy = host == "0.0.0.0" || host == "::" || host == "0" || host.endsWith(".invalid")
        if (!knownDummy && !reservedDummy) return false
        return name in weak || exact.any { phrase -> (" $name ").contains(" $phrase ") }
    }
}
