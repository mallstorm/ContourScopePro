package ms.contour.scope.keys

import org.json.JSONArray
import org.json.JSONObject
import java.net.URI
import java.util.Locale

/** Import only directives that the bundled userspace endpoint actually honors. */
internal class OpenVpnProfile private constructor(
    val host: String,
    val port: Int,
    private val network: String,
    private val blocks: Map<String, String>,
    private val directives: Map<String, List<String>>,
) {
    fun endpoint(): JSONObject {
        val tls = JSONObject().put("certificate", JSONArray().put(blocks.getValue("ca")))
            .put("remote_certificate_tls", "server")
        blocks["cert"]?.let {
            tls.put("client_certificate", JSONArray().put(it))
            tls.put("client_key", JSONArray().put(blocks.getValue("key")))
        }
        directives["verify-x509-name"]?.let { args ->
            tls.put("server_name", args[0]).put("server_name_type", args.getOrElse(1) { "subject" })
        }
        directives["tls-version-min"]?.first()?.let { tls.put("version_min", it) }
        controls.firstOrNull { it in blocks }?.let { tag ->
            val wrap = JSONObject().put("type", tag.replace('-', '_')).put("key", JSONArray().put(blocks.getValue(tag)))
            directives["key-direction"]?.first()?.let { wrap.put("direction", if (it == "1") "client" else "server") }
            tls.put("control_wrap", wrap)
        }
        val out = JSONObject().put("type", "openvpn-client").put("tag", "test-out")
            .put("mode", "tls").put("system", false)
            .put("server", host).put("server_port", port).put("network", network).put("tls", tls)
        listOf("cipher", "auth", "data-ciphers-fallback").forEach { opt ->
            directives[opt]?.first()?.let { out.put(opt.replace('-', '_'), it) }
        }
        directives["data-ciphers"]?.first()?.let { out.put("data_ciphers", JSONArray(it.split(':'))) }
        return out
    }

    companion object {
        private val controls = setOf("tls-auth", "tls-crypt", "tls-crypt-v2")
        private val inline = setOf("ca", "cert", "key") + controls
        private val tag = Regex("<(/?)([a-zA-Z0-9-]+)>")
        private val word = Regex("[A-Za-z0-9_-]+")
        private val simpleName = Regex("[A-Za-z0-9_.=,@/+:-]{1,253}")

        fun parse(source: String): OpenVpnProfile {
            require(source.length <= 262144) { "Файл OpenVPN больше 256 КБ" }
            val blocks = mutableMapOf<String, String>()
            val directives = mutableMapOf<String, List<String>>()
            var pending: String? = null
            val body = StringBuilder()
            for (raw in source.removePrefix("\uFEFF").lineSequence()) {
                val line = raw.trim()
                val marker = tag.matchEntire(line)
                val open = pending
                if (open != null) {
                    if (marker != null) {
                        require(marker.groupValues[1] == "/" && marker.groupValues[2].lowercase(Locale.ROOT) == open) {
                            "Неверно закрыт встроенный блок OpenVPN"
                        }
                        val contents = body.toString().trim()
                        require(contents.isNotEmpty()) { "Пустой встроенный блок OpenVPN" }
                        blocks[open] = contents
                        pending = null
                    } else body.appendLine(line)
                    continue
                }
                if (line.isEmpty() || line.startsWith('#') || line.startsWith(';')) continue
                if (marker != null) {
                    val name = marker.groupValues[2].lowercase(Locale.ROOT)
                    require(marker.groupValues[1].isEmpty() && name in inline && name !in blocks) {
                        "Неподдерживаемый или повторный блок OpenVPN"
                    }
                    pending = name
                    body.clear()
                    continue
                }
                val tokens = line.split(Regex("\\s+")).takeWhile { !it.startsWith('#') && !it.startsWith(';') }
                val option = tokens.first().lowercase(Locale.ROOT)
                val args = tokens.drop(1)
                require(option !in directives) { if (option == "remote") "Поддерживается только один сервер remote" else "Повторная директива OpenVPN" }
                when (option) {
                    "client", "tls-client", "nobind", "persist-key", "persist-tun", "pull",
                    "auth-nocache" -> require(args.isEmpty()) { "Неожиданные параметры OpenVPN" }
                    "dev" -> require(args == listOf("tun")) { "OpenVPN поддерживает только dev tun" }
                    "proto" -> protocol(args.singleOrNull())
                    "remote" -> require(args.size in 1..3) { "Ожидается remote: сервер, порт и необязательный протокол" }
                    "remote-cert-tls" -> require(args == listOf("server")) { "Ожидается remote-cert-tls server" }
                    "verify-x509-name" -> require(args.size in 1..2 && simpleName.matches(args[0]) &&
                        args.getOrElse(1) { "subject" } in setOf("subject", "name", "name-prefix")) {
                        "Поддерживается простое имя сертификата без кавычек, с типом subject, name или name-prefix"
                    }
                    "cipher", "auth", "data-ciphers-fallback" -> require(args.size == 1 && word.matches(args[0])) {
                        "Некорректный алгоритм OpenVPN"
                    }
                    "data-ciphers" -> require(args.size == 1 && args[0].split(':').all(word::matches)) {
                        "Некорректный список шифров OpenVPN"
                    }
                    "tls-version-min" -> require(args.size == 1 && args[0] in setOf("1.2", "1.3")) { "Поддерживается TLS 1.2 или 1.3" }
                    "key-direction" -> require(args == listOf("0") || args == listOf("1")) { "Ожидается key-direction 0 или 1" }
                    "verb" -> require(args.size == 1 && (args[0].toIntOrNull() ?: -1) in 0..11) { "Некорректный параметр verb" }
                    "auth-user-pass" -> throw IllegalArgumentException("OpenVPN с логином и паролем пока не поддерживается")
                    in inline -> throw IllegalArgumentException("Внешние файлы OpenVPN не поддерживаются; нужен единый .ovpn")
                    else -> throw IllegalArgumentException(
                        "Не поддерживается директива OpenVPN" + if (word.matches(option)) ": ${option.take(60)}" else "")
                }
                directives[option] = args
            }
            require(pending == null) { "Не закрыт встроенный блок OpenVPN" }
            require("ca" in blocks) { "Нужен встроенный <ca> в .ovpn" }
            require(("cert" in blocks) == ("key" in blocks)) { "Добавьте <cert> и <key> вместе или уберите оба" }
            require(controls.count { it in blocks } <= 1) { "Допускается один блок защиты TLS-канала" }
            require("key-direction" !in directives || "tls-auth" in blocks) { "key-direction требует <tls-auth>" }
            val remote = directives["remote"] ?: throw IllegalArgumentException("Нет директивы remote")
            val host = remote[0].removeSurrounding("[", "]")
            val uri = runCatching { URI("http", null, host, -1, null, null, null) }.getOrNull()
            require(uri?.host != null) { "Некорректный адрес OpenVPN remote" }
            val port = if (remote.size == 1) 1194 else remote[1].toIntOrNull()
            require(port != null && port in 1..65535) { "Некорректный порт OpenVPN remote" }
            val selected = remote.getOrNull(2) ?: directives["proto"]?.first() ?: "udp"
            return OpenVpnProfile(host, port, protocol(selected), blocks, directives)
        }

        private fun protocol(value: String?): String = when (value?.lowercase(Locale.ROOT)) {
            "udp" -> "udp"
            "tcp", "tcp-client" -> "tcp"
            else -> throw IllegalArgumentException("OpenVPN поддерживает proto udp, tcp или tcp-client")
        }
    }
}
