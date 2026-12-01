package ms.contour.scope.uce

import android.content.Context
import ms.contour.scope.storage.SecureStore
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

interface SecretCipher {
    fun seal(text: String): String
    fun open(sealed: String): String
}

/**
 * Конвертное шифрование: случайный ключ данных хранится в [SecureStore] (защищён ключом Android Keystore),
 * поля базы шифруются им в памяти — это позволяет пакетно записывать тысячи профилей.
 */
class KeystoreSecretCipher(context: Context) : SecretCipher {
    private val app = context.applicationContext
    private val delegate: AesCipher by lazy { AesCipher(dataKey()) }

    private fun dataKey(): ByteArray = synchronized(LOCK) {
        val store = SecureStore(app)
        val saved = store.get(NAME)
        if (saved.isNotEmpty()) return java.util.Base64.getDecoder().decode(saved)
        val fresh = ByteArray(32).also { SecureRandom().nextBytes(it) }
        store.put(NAME, java.util.Base64.getEncoder().encodeToString(fresh))
        check(store.get(NAME).isNotEmpty()) { "Android Keystore недоступен: секреты не сохраняются" }
        fresh
    }

    override fun seal(text: String) = delegate.seal(text)
    override fun open(sealed: String) = delegate.open(sealed)

    private companion object { const val NAME = "uce.data.key.v1"; val LOCK = Any() }
}

class AesCipher(key: ByteArray) : SecretCipher {
    private val spec = SecretKeySpec(key, "AES")
    private val random = SecureRandom()

    override fun seal(text: String): String {
        val iv = ByteArray(12).also { random.nextBytes(it) }
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, spec, GCMParameterSpec(128, iv))
        return java.util.Base64.getEncoder().encodeToString(iv + cipher.doFinal(text.toByteArray(Charsets.UTF_8)))
    }

    override fun open(sealed: String): String {
        val data = java.util.Base64.getDecoder().decode(sealed)
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.DECRYPT_MODE, spec, GCMParameterSpec(128, data, 0, 12))
        return String(cipher.doFinal(data, 12, data.size - 12), Charsets.UTF_8)
    }
}
