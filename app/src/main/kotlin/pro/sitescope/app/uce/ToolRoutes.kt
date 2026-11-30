package pro.sitescope.app.uce

import android.content.Context
import java.io.IOException
import java.net.URL
import java.net.URLConnection

/** Группы инструментов, веб-запросы которых подчиняются выбранному маршруту. [limits] показывается пользователю. */
enum class RoutedArea(val title: String, val limits: String) {
    SITE("Сайты и SEO", "По маршруту идут веб-запросы. DNS, проверка сертификата и портов — по системному."),
    IP("IP и базы адресов", "По маршруту идут веб-запросы и загрузка баз. DNS и трассировка — по системному."),
    SPEED("Скорость сети", "По маршруту идут отклик, скачивание и отдача."),
    TV("Телевидение", "По маршруту идут плейлисты, телепрограмма, проверка и запись по HTTP. Плеер — по системному.")
}

/**
 * Выбор маршрута для внутренних инструментов. По умолчанию поведение приложения не меняется.
 * Если выбранный маршрут недоступен, запрос завершается ошибкой и напрямую не уходит.
 */
object ToolRoutes {
    @Volatile private var chosen: Map<RoutedArea, NetworkRoute> = emptyMap()
    @Volatile private var environment: () -> RouteContext = { RouteContext() }
    @Volatile private var save: (RoutedArea, NetworkRoute) -> Unit = { _, _ -> }

    fun init(context: Context, environment: () -> RouteContext) {
        val prefs = context.applicationContext.getSharedPreferences("tool_routes", Context.MODE_PRIVATE)
        configure(RoutedArea.entries.associateWith { area ->
            NetworkRoute.entries.firstOrNull { it.name == prefs.getString(area.name, null) } ?: NetworkRoute.SYSTEM_DEFAULT
        }, environment) { area, route -> prefs.edit().putString(area.name, route.name).apply() }
    }

    internal fun configure(routes: Map<RoutedArea, NetworkRoute>, environment: () -> RouteContext, save: (RoutedArea, NetworkRoute) -> Unit = { _, _ -> }) {
        chosen = routes; this.environment = environment; this.save = save
    }

    fun route(area: RoutedArea) = chosen[area] ?: NetworkRoute.SYSTEM_DEFAULT

    fun select(area: RoutedArea, route: NetworkRoute) {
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
        if (route(area) == NetworkRoute.SYSTEM_DEFAULT) return url.openConnection()
        // Адреса своей сети внешний сервер всё равно не увидит.
        if (isLocalHost(url.host)) return url.openConnection(java.net.Proxy.NO_PROXY)
        val traffic = if (url.protocol.equals("http", true)) Traffic.HTTP else Traffic.HTTPS
        return when (val d = decision(area, traffic)) {
            is RouteDecision.Allowed -> d.proxy?.let { url.openConnection(it) } ?: url.openConnection()
            is RouteDecision.Refused -> throw IOException("Маршрут «${route(area).title}»: ${d.reason}")
        }
    }

    private fun isLocalHost(host: String) = pro.sitescope.app.vpn.TunnelProxy.isLocalHost(host.lowercase())
}
