package ms.contour.scope.smartdns

import android.content.Context
import android.net.Network
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.util.AtomicFile
import ms.contour.scope.diagnostics.BlockingProbe
import ms.contour.scope.diagnostics.ProbeTarget
import ms.contour.scope.network.SafeHttp
import org.json.JSONObject
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.InputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.URI
import java.net.Socket
import java.util.Base64
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory
import kotlin.random.Random

internal const val REGISTRY_URL = "https://raw.githubusercontent.com/mallstorm/OmniChat-DNS-Registry/main/dns-registry.json"
private const val SNAPSHOT = "smart-dns-registry.json"
private const val TIMEOUT = 3000
private const val MAX_REGISTRY = 512 * 1024
internal data class DnsProfile(val id: String, val name: String, val doh: String?, val dot: String?, val notice: String? = null,
    val diagnosticOnly: Boolean = false, val localCandidate: Boolean = false, val doq: String? = null)
internal data class DnsCatalog(val providers: List<DnsProfile>, val renewed: String, val source: String,
    val diagnostics: List<DnsProfile> = providers)
internal data class DnsAddresses(val ips: List<InetAddress>, val details: String)

internal object SmartDnsClient {
    fun doh(raw: String): String? = runCatching {
        val u = URI(raw.trim())
        require(u.scheme == "https" && u.host != null && u.rawUserInfo == null && u.rawQuery == null && u.rawFragment == null)
        require(u.port == -1 || u.port == 443)
        require((u.rawPath?.length ?: 0) <= 256 && ProbeTarget.parse(u.host) != null)
        u.toASCIIString()
    }.getOrNull()

    fun dot(raw: String): String? = runCatching {
        val host = raw.trim().removePrefix("tls://").removeSuffix(":853").removeSuffix(".")
        require(host.matches(Regex("[a-zA-Z0-9.-]{1,253}")))
        val t = requireNotNull(ProbeTarget.parse(host))
        t.host
    }.getOrNull()

    // Only provider-documented endpoints. A DoH hostname alone does not prove QUIC.
    internal fun documentedDoq(id: String, https: String?): String? = when {
        id == "dns-ai" && https == "https://dns.dns-ai.ru/dns-query" -> "dns.dns-ai.ru"
        id == "magicdns" && https == "https://dns.magicdns.ru/dns-query" -> "dns.magicdns.ru"
        id == "magicdns-alt" && https == "https://api.magicinfo.art/dns-query" -> "api.magicinfo.art"
        else -> null
    }

    internal fun decode(bytes: ByteArray, source: String): DnsCatalog {
        val json = JSONObject(bytes.toString(Charsets.UTF_8))
        require(json.getInt("version") == 1) { "Неизвестная версия реестра" }
        val rows = json.getJSONArray("providers")
        require(rows.length() <= 150) { "Слишком большой реестр" }
        val providers = (0 until rows.length()).mapNotNull { i ->
            val p = rows.getJSONObject(i)
            val id = p.optString("id").takeIf { it.matches(Regex("[a-zA-Z0-9._-]{1,72}")) } ?: return@mapNotNull null
            val name = p.optString("name").take(100).ifBlank { id }
            val protocols = p.optJSONObject("protocols") ?: return@mapNotNull null
            val https = doh(protocols.optString("doh"))
            // Provider documentation, not a guess based on the DoH hostname.
            val documented = when {
                id == "comss-one" && https == "https://dns.comss.one/dns-query" ->
                    "dns.comss.one" to "Comss сообщает, что доступ к ChatGPT, Claude и Gemini через его DNS больше не работает."
                id == "xbox-dns" && https == "https://xbox-dns.ru/dns-query" ->
                    "xbox-dns.ru" to "На сайте Xbox DNS опубликовано предупреждение о недоступности сервиса. Проверяйте отклик перед применением."
                id == "dns-ai" && https == "https://dns.dns-ai.ru/dns-query" -> "dns.dns-ai.ru" to "Доступ к ИИ зависит от сети; проверяйте перед применением."
                id == "malw-link" && https == "https://dns.malw.link/dns-query" -> "dns.malw.link" to "Провайдер документирует DoH и DoT."
                id == "malw-link-cloudflare" && https == "https://5u35p8m9i7.cloudflare-gateway.com/dns-query" ->
                    "5u35p8m9i7.cloudflare-gateway.com" to "Альтернативный вход того же провайдера."
                else -> null
            }
            val tls = dot(protocols.optString("dot"))
            if (https == null && tls == null) null
            else p.optInt("priority", 100) to DnsProfile(id, name, https, tls,
                listOfNotNull(documented?.second, p.optString("notes").take(240).takeIf { it.isNotBlank() }).joinToString(" ").takeIf { it.isNotBlank() },
                diagnosticOnly = !p.optBoolean("enabled"), localCandidate = p.optBoolean("candidate"), doq = dot(protocols.optString("doq"))?.takeIf { it == documentedDoq(id, https) })
        }.sortedBy { it.first }.map { it.second }.distinctBy { it.id }
        val selectable = providers.filterNot { it.diagnosticOnly }
        require(providers.isNotEmpty()) { "Реестр не содержит корректных профилей" }
        return DnsCatalog(selectable, json.optString("updated").take(50), source, providers)
    }

    // Only the GitHub registry and last successfully downloaded copy contain providers.
    // Device decisions are a separate overlay and never modify the repository.
    fun offline(context: Context): DnsCatalog {
        val cache = AtomicFile(File(context.filesDir, SNAPSHOT))
        val raw = runCatching { cache.openRead().use { decode(bounded(it, MAX_REGISTRY), "Последний загруженный") } }
            .getOrElse { DnsCatalog(emptyList(), "", "Каталог ещё не загружен", emptyList()) }
        return DnsAvailability.apply(context, raw)
    }

    /** First use after a fresh install: fetch only on an available direct network. */
    fun loadOrRefresh(context: Context, requiredId: String? = null): DnsCatalog {
        val cached = offline(context)
        if (cached.diagnostics.isNotEmpty() && (requiredId == null || cached.diagnostics.any { it.id == requiredId })) return cached
        val manager = context.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val net = manager.activeNetwork ?: return cached
        if (manager.getNetworkCapabilities(net)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) != false) return cached
        return runCatching { refresh(context, net) }.getOrElse { cached }
    }

    fun refresh(context: Context, net: Network): DnsCatalog {
        val data = get(net, REGISTRY_URL, "application/json", MAX_REGISTRY)
        val parsed = decode(data, "GitHub")
        val cache = AtomicFile(File(context.filesDir, SNAPSHOT))
        val stream = cache.startWrite()
        try { stream.write(data); cache.finishWrite(stream) }
        catch (e: Exception) { cache.failWrite(stream); throw e }
        return DnsAvailability.apply(context, parsed)
    }

    fun resolve(net: Network, profile: DnsProfile, name: String): DnsAddresses =
        resolveWith { type -> lookup(net, profile, name, type) }

    internal fun resolveWith(query: (Int) -> List<InetAddress>): DnsAddresses {
        val details = mutableListOf<String>()
        val results = listOf(1, 28).flatMap { type ->
            val family = if (type == 1) "A" else "AAAA"
            try {
                val data = query(type)
                details += "$family: ${if (data.isEmpty()) "нет записей" else data.size.toString()}"
                data.filter(BlockingProbe::isPublic)
            } catch (e: Exception) {
                if (e is java.util.concurrent.CancellationException || e is InterruptedException) throw e
                details += "$family: ${if (e is DnsResponseError || e is SmartDnsHttpError) e.message else e.javaClass.simpleName}"
                emptyList()
            }
        }.distinct()
        return DnsAddresses(results, details.joinToString(" · "))
    }

    fun preflight(net: Network, profile: DnsProfile): SmartDnsPreflight.Result =
        SmartDnsPreflight.check { lookup(net, profile, SmartDnsPreflight.HOST, 1) }

    private fun lookup(net: Network, profile: DnsProfile, host: String, type: Int): List<InetAddress> {
        val url = profile.doh
        if (url != null) {
            // RFC 8484: the ID should be zero for HTTP cache compatibility.
            val query = DnsWire.query(host, type, 0)
            val token = Base64.getUrlEncoder().withoutPadding().encodeToString(query)
            val bytes = get(net, "$url?dns=$token", "application/dns-message", 65535)
            return DnsWire.addresses(bytes, host, type, 0)
        }
        val id = Random.nextInt(65536)
        val query = DnsWire.query(host, type, id)
        return DnsWire.addresses(tlsQuery(net, requireNotNull(profile.dot), query), host, type, id)
    }

    private fun tlsQuery(net: Network, host: String, query: ByteArray): ByteArray {
        val ip = net.getAllByName(host).firstOrNull(BlockingProbe::isPublic) ?: throw DnsResponseError("Нет публичного IP у DoT")
        val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
        return net.socketFactory.createSocket().use { socket: Socket ->
            socket.connect(InetSocketAddress(ip, 853), TIMEOUT)
            socket.soTimeout = TIMEOUT
            (factory.createSocket(socket, host, 853, false) as SSLSocket).use { tls ->
                tls.soTimeout = TIMEOUT
                tls.sslParameters = tls.sslParameters.apply { endpointIdentificationAlgorithm = "HTTPS"; serverNames = listOf(SNIHostName(host)) }
                tls.startHandshake()
                DataOutputStream(tls.outputStream).apply { writeShort(query.size); write(query); flush() }
                val input = DataInputStream(tls.inputStream)
                ByteArray(input.readUnsignedShort()).also { input.readFully(it) }
            }
        }
    }

    private fun get(net: Network, url: String, accept: String, limit: Int): ByteArray {
        val response = SafeHttp.onNetwork(net).get(SafeHttp.Request(
            url = url, userProvided = false, requireHttps = true, maxBytes = limit, maxRedirects = 0,
            connectTimeoutMs = TIMEOUT, readTimeoutMs = TIMEOUT, deadlineMs = 7500,
            headers = mapOf("Accept" to accept),
            acceptType = { accept != "application/dns-message" || it.substringBefore(';').trim() == accept },
        ))
        if (accept == "application/dns-message") {
            if (response.status != 0 && response.status != 200)
                throw SmartDnsHttpError("DoH вернул HTTP ${response.status} вместо DNS-ответа")
            if (response.failure == SafeHttp.Failure.TYPE) throw SmartDnsHttpError("DoH вернул ответ не в формате DNS")
            if (!response.ok) throw SmartDnsHttpError(SmartDnsPreflight.transportDetail(response.detail.ifBlank { response.failure.name }))
        } else if (!response.ok) {
            throw DnsResponseError(if (response.status != 0 && response.status != 200) "HTTP ${response.status} у реестра"
                else "Сбой реестра: ${response.detail.ifBlank { response.failure.name }}")
        }
        return response.body
    }

    private fun bounded(input: InputStream, limit: Int): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        val buffer = ByteArray(4096)
        while (true) {
            val count = input.read(buffer)
            if (count < 0) return out.toByteArray()
            if (out.size() + count > limit) throw DnsResponseError("Ответ превышает лимит")
            out.write(buffer, 0, count)
        }
    }
}
