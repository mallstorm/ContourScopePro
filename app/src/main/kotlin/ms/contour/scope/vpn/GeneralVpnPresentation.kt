package ms.contour.scope.vpn

data class GeneralVpnProfile(val id: String, val name: String, val protocol: String, val endpoint: String,
    val transport: String = "", val source: Boolean = false, val favorite: Boolean = false,
    val ping: Long? = null, val selected: Boolean = false, val running: Boolean = false, val placeholder: Boolean = false)
data class GeneralVpnSource(val id: String, val name: String, val host: String, val count: Int, val updatedAt: Long)
enum class GeneralVpnFilter(val title: String) { ALL("Все"), SUBSCRIPTIONS("Подписки"), MANUAL("Ручные") }
enum class GeneralVpnSort(val title: String) { PING("Пинг ↑"), NAME("Название"), RECENT("Исходный порядок") }

internal object GeneralVpnPresentation {
    fun statusTitle(selecting:Boolean,active:Boolean,busy:Boolean,stopping:Boolean,
                    verified:Boolean,failed:Boolean,pending:Boolean,error:Boolean):String = when {
        selecting&&active -> "Проверяем новый сервер…"
        busy -> if(stopping)"Отключаемся…" else "Подключаемся…"
        active -> when {
            verified -> "HTTPS подтверждён"
            pending -> "Туннель активен · проверяем"
            failed -> "Туннель активен · выход не подтверждён"
            else -> "Туннель активен · выход не проверен"
        }
        error -> "Ошибка подключения"
        else -> "VPN выключен"
    }
    /** The runtime receipt is the authoritative row; only an independent UI note needs a second row. */
    fun distinctNote(message: String, note: String): String? =
        note.takeIf { it.isNotBlank() && it.trim() != message.trim() }
    fun rate(value: Long): String = when {
        value < 0 -> "—"
        value >= 1024*1024 -> String.format(java.util.Locale.ROOT,"%.1f МБ/с",value/(1024.0*1024))
        value >= 1024 -> (value/1024).toString()+" КБ/с"
        else -> value.toString()+" Б/с"
    }
    fun duration(millis: Long): String {
        val seconds=(millis.coerceAtLeast(0)/1000)
        return String.format(java.util.Locale.ROOT,"%02d:%02d:%02d",seconds/3600,seconds/60%60,seconds%60)
    }
    fun canSelect(loading:Boolean,selecting:Boolean,busy:Boolean,active:Boolean,xray:Boolean) = !loading && !selecting && !busy && (!active || xray)
    /** Retry only the exact user-authorized failed general-Xray ticket, never a late error after Stop. */
    fun canRetryFailedSession(ticket: Long, slot: ms.contour.scope.vpn.session.VpnSlot): Boolean =
        ticket > 0 && slot.request == ticket && slot.owner == ms.contour.scope.vpn.session.VpnOwner.HOSTS_XRAY &&
            slot.phase in setOf(ms.contour.scope.vpn.session.VpnPhase.ERROR, ms.contour.scope.vpn.session.VpnPhase.BLOCKED)
    fun height(columns: Int) = when(columns) { 1 -> 56; 3 -> 55; else -> 64 }
    /** Keep all three approved densities at normal scale. Only adapt rendering, never overwrite preference. */
    fun responsiveColumns(requested:Int,widthDp:Int,fontScale:Float):Int {
        val safe=columns(requested)
        val maximum=when { widthDp<300 || fontScale>=1.5f -> 1; fontScale>=1.25f || widthDp<330 -> 2; else -> 3 }
        return minOf(safe,maximum)
    }
    fun responsiveHeight(columns:Int,fontScale:Float):Int =
        kotlin.math.ceil(height(columns)*fontScale.coerceIn(1f,2.5f)).toInt()
    fun columns(value: Int) = value.coerceIn(1,3)
    fun visible(profiles: List<GeneralVpnProfile>, query: String, filter: GeneralVpnFilter,
        favorites: Boolean, sort: GeneralVpnSort): List<GeneralVpnProfile> {
        val q = query.trim()
        val filtered = profiles.filter { p ->
            (!favorites || p.favorite) && (filter == GeneralVpnFilter.ALL || p.source == (filter == GeneralVpnFilter.SUBSCRIPTIONS)) &&
                (q.isEmpty() || p.name.contains(q,true) || p.endpoint.contains(q,true) || p.protocol.contains(q,true))
        }
        val order=profiles.mapIndexed {index,p->p.id to index}.toMap()
        val comparator: Comparator<GeneralVpnProfile> = when(sort) {
            GeneralVpnSort.PING -> compareBy<GeneralVpnProfile> { it.ping?.takeIf { v -> v >= 0 } ?: Long.MAX_VALUE }.thenBy { it.name.lowercase() }
            GeneralVpnSort.NAME -> compareBy { it.name.lowercase() }
            GeneralVpnSort.RECENT -> compareBy { order[it.id] ?: Int.MAX_VALUE }
        }
        return filtered.sortedWith(compareByDescending<GeneralVpnProfile> { it.running }.then(comparator))
    }
    fun title(name: String): String { val flag=flag(name);return if(flag=="◉")name else name.replaceFirst(flag,"").trim() }
    fun masked(endpoint: String): String {
        val host = endpoint.substringBeforeLast(':',endpoint)
        val port = endpoint.substringAfterLast(':',"")
        val visible = if (host.contains(':')) host.take(10)+"…" else if (host.split('.').size==4 && host.all { it.isDigit() || it=='.' })
            host.split('.').take(2).joinToString(".")+".•••" else host.take(24)
        return visible + if (port.toIntOrNull()!=null) ":"+port else ""
    }
    /** Country identity is only a flag explicitly present in the supplied name, never a latency/geolocation guess. */
    fun flag(name: String): String {
        val points = name.codePoints().toArray()
        for (i in 0 until points.size-1)
            if (points[i] in 0x1F1E6..0x1F1FF && points[i+1] in 0x1F1E6..0x1F1FF)
                return String(Character.toChars(points[i]))+String(Character.toChars(points[i+1]))
        return "◉"
    }
}
