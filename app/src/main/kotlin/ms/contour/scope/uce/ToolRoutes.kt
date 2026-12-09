package ms.contour.scope.uce

import android.content.Context
import java.io.IOException
import java.net.URL
import java.net.URLConnection

/** Группы инструментов, веб-запросы которых подчиняются выбранному маршруту. [limits] показывается пользователю. */
enum class RoutedArea(val title: String, val limits: String) {
    SITE("Сайты и SEO", "По маршруту идут веб-запросы. DNS, проверка сертификата и портов — по системному."),
    IP("IP и базы адресов", "По маршруту идут веб-запросы и загрузка баз. DNS и трассировка — по системному."),
    SPEED("Скорость сети", "По маршруту идут отклик, скачивание и отдача."),
    TV("Телевидение", "По маршруту идут плейлисты, телепрограмма, проверка, запись и HTTP(S)-плеер. Локальные адреса без прокси, UDP и RTSP используют профиль исходной сети."),
    BROWSER("Встроенный браузер", "По маршруту идут страницы и их содержимое. Скачивание файлов — только после вашего согласия, WebRTC — по системному; onion и I2P — своими путями."),
    CHECKS("Проверка подключений", "По маршруту идут проверки веб-адресов и TCP-портов сохранённых подключений. Поиск в локальной сети — по системному.")
}

/**
 * Выбор маршрута для внутренних инструментов. По умолчанию поведение приложения не меняется.
 * Если выбранный маршрут недоступен, запрос завершается ошибкой и напрямую не уходит.
 */
object ToolRoutes {
    const val PREFS = "tool_routes"
    @Volatile private var chosen: Map<RoutedArea, NetworkRoute> = emptyMap()
    @Volatile private var environment: () -> RouteContext = { RouteContext() }
    @Volatile private var save: (RoutedArea, NetworkRoute) -> Unit = { _, _ -> }

    fun init(context: Context, environment: () -> RouteContext) {
        val prefs = context.applicationContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        configure(read(prefs), environment) { area, route -> prefs.edit().putString(area.name, route.name).apply() }
    }

    /** Refresh only persisted choices after import, retaining the live route provider and writer. */
    @Synchronized
    fun reloadPreferences(context: Context) {
        chosen = read(context.applicationContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE))
    }

    private fun read(prefs: android.content.SharedPreferences): Map<RoutedArea, NetworkRoute> {
        val values = prefs.all
        return RoutedArea.entries.associateWith { area ->
            NetworkRoute.entries.firstOrNull { it.name == values[area.name] } ?: NetworkRoute.SYSTEM_DEFAULT
        }
    }

    internal fun configure(routes: Map<RoutedArea, NetworkRoute>, environment: () -> RouteContext, save: (RoutedArea, NetworkRoute) -> Unit = { _, _ -> }) {
        chosen = routes; this.environment = environment; this.save = save
    }

    fun route(area: RoutedArea) = chosen[area] ?: NetworkRoute.SYSTEM_DEFAULT

    @Synchronized fun select(area: RoutedArea, route: NetworkRoute) {
        chosen = chosen + (area to route); save(area, route)
    }

    /** Что фактически произойдёт с запросом этой группы. */
    fun decision(area: RoutedArea, traffic: Traffic = Traffic.HTTPS): RouteDecision {
        val route = route(area)
        // Для поведения по умолчанию окружение не опрашивается.
        if (route == NetworkRoute.SYSTEM_DEFAULT) return RouteDecision.Allowed(null, "Системный маршрут")
        return RouteResolver.resolve(route, traffic, environment())
    }

    fun describe(area: RoutedArea): String = when (val d = decision(area)) {
        is RouteDecision.Allowed -> d.actual
        is RouteDecision.Refused -> "Недоступен: ${d.reason}"
    }

    @JvmStatic @Throws(IOException::class)
    fun open(area: RoutedArea, url: URL): URLConnection {
        return httpProxy(area, url)?.let(url::openConnection) ?: url.openConnection()
    }

    /** Одинаковое решение для URLConnection и HTTP-плеера; null сохраняет системный маршрут. */
    internal fun httpProxy(area: RoutedArea, url: URL): java.net.Proxy? {
        val selected = route(area)
        if (selected == NetworkRoute.SYSTEM_DEFAULT) return null
        if (isLocalHost(url.host)) return java.net.Proxy.NO_PROXY
        val traffic = if (url.protocol.equals("http", true)) Traffic.HTTP else Traffic.HTTPS
        return when (val d = RouteResolver.resolve(selected, traffic, environment())) {
            is RouteDecision.Allowed -> d.proxy
            is RouteDecision.Refused -> throw IOException("Маршрут «${selected.title}»: ${d.reason}")
        }
    }

    /** TCP-соединение с узлом по маршруту группы; имя за прокси разрешает внешняя сторона. */
    @JvmStatic @Throws(IOException::class)
    fun connect(area: RoutedArea, host: String, port: Int, timeoutMs: Int): java.net.Socket {
        var proxy: java.net.Proxy? = null
        if (route(area) != NetworkRoute.SYSTEM_DEFAULT && !isLocalHost(host)) when (val d = decision(area, Traffic.TCP)) {
            is RouteDecision.Allowed -> proxy = d.proxy?.takeIf { it.type() != java.net.Proxy.Type.DIRECT }
            is RouteDecision.Refused -> throw IOException("Маршрут «${route(area).title}»: ${d.reason}")
        }
        if (proxy == null) {
            val socket = java.net.Socket()
            try { socket.connect(java.net.InetSocketAddress(host, port), timeoutMs) } catch (e: Exception) { socket.close(); throw e }
            return socket
        }
        val address = proxy.address() as java.net.InetSocketAddress
        val kind = if (proxy.type() == java.net.Proxy.Type.HTTP) Protocol.HTTP else Protocol.SOCKS5
        return ProxyClient.tunnel(Upstream(kind, address.hostString, address.port), host, port, timeoutMs)
    }

    private fun isLocalHost(host: String) = ms.contour.scope.vpn.TunnelProxy.isLocalHost(host.lowercase())
}
