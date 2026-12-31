package ms.contour.scope.uce

/** One card can have several UID-specific exits. Aggregate one health record per card
 * and count one observation per remote server in each monitor round. */
internal data class AppRouteHealthRound(
    val health: Map<String, CardHealth>, val down: List<Long>, val serverOk: Map<Long, Boolean>
) {
    companion object {
        fun resetNetwork(state: AppRoutesState): AppRoutesState {
            fun clear(rows:Map<String,CardHealth>)=rows.mapValues { (_,h) ->
                h.copy(ok=null,text="Новая сеть · контроль ожидается",checkedAt=0)
            }
            return state.copy(directIp="",health=clear(state.health),siteHealth=clear(state.siteHealth))
        }

        fun collect(exits: List<AppExit>, exitCards: List<List<String>>, cards: List<AppRoute>,
                    results: Map<Int, ExitCheck>, dnsHealth: Map<String, ExitCheck>, existing: Map<String, CardHealth>,
                    now: Long = System.currentTimeMillis()): AppRouteHealthRound {
            val byCard = LinkedHashMap<String, MutableList<CardHealth>>()
            val byServer = LinkedHashMap<Long, MutableList<Boolean>>()
            val down = mutableListOf<Long>()
            fun remember(ids: List<String>, health: CardHealth) {
                ids.forEach { byCard.getOrPut(it) { mutableListOf() } += health }
            }
            exits.forEachIndexed { i, exit ->
                val ids = exitCards[i]
                val id = ids.firstOrNull()?.let(existing::get)?.serverId ?: return@forEachIndexed
                if (exit.dead) {
                    down += id
                    remember(ids, CardHealth(id, false, "Выход закрыт", now))
                } else if (exit.direct) {
                    ids.forEach { cardId ->
                        val dns = dnsHealth[cardId]
                        val policy = cards.firstOrNull { it.id == cardId }?.smartDns
                        val tested=results[i]
                        remember(listOf(cardId), CardHealth(id, if (policy != null) dns?.ok else tested?.ok,
                            (if (policy != null) dns?.text ?: "DoH ещё не проверен" else if(tested==null) "Напрямую, без сервера · доступ ещё не проверен" else "Напрямую, без сервера") +
                            tested?.text.orEmpty().let { if (it.isEmpty()) "" else " · $it" }, if(dns==null && tested==null)0 else now))
                    }
                } else {
                    val result = results[i] ?: return@forEachIndexed
                    remember(ids, CardHealth(id, result.ok, result.text + if (exit.quicVerified) " · QUIC подтверждён" else "", now))
                    byServer.getOrPut(id) { mutableListOf() } += result.ok
                }
            }
            return AppRouteHealthRound(byCard.mapValues { (_, checks) -> AppAdUidPolicy.combineHealth(checks) },
                down.distinct(), byServer.mapValues { (_, checks) -> checks.all { it } })
        }
    }
}
