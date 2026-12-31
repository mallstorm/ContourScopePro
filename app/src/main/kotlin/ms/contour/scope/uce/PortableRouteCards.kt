package ms.contour.scope.uce

import android.content.Context
import kotlinx.coroutines.runBlocking
import ms.contour.scope.vpn.session.VpnSessionManager
import org.json.JSONArray

/** No portable server IDs, credentials, decrypted traffic or previously armed advertisement observations. */
object PortableRouteCards {
    private val pkg=Regex("[a-zA-Z][a-zA-Z0-9_]*(\\.[a-zA-Z][a-zA-Z0-9_]*)+")
    private fun label(value:String, fallback:String):String =
        value.trim().takeIf{it.isNotEmpty()&&it.length<=120&&it.none(Char::isISOControl)&&!it.contains("://")}?:fallback

    fun portable(cards:List<AppRoute>):List<AppRoute> {
        require(cards.size<=300){"Слишком много карточек маршрутизации для копии"}
        return AppRoutes.normalize(cards).map{ raw ->
        val card=raw.migrateAds()
        // Preserve the policy, not any database/server identity. Disabled until user reviews and assigns remote exits.
        card.copy(label=label(card.label,card.pkg),extra=card.extra.map{AppRef(it.pkg,label(it.label,it.pkg))},
            enabled=false,serverId=if(card.serverId==AppRoutes.DIRECT)AppRoutes.DIRECT else 0,
            reserve=emptyList(),autoReserve=false,anyCountry=false,record=false,decrypt=false,
            siteServer=if(card.siteServer==AppRoutes.DIRECT)AppRoutes.DIRECT else 0,
            rotateMinutes=0,key="",adSessions=emptyMap())
        }
    }

    @JvmStatic fun export(context:Context):JSONArray =
        JSONArray(AppRoutes.encode(portable(AppRoutes.load(UceEngine.get(context).db))))

    @JvmStatic fun validate(raw:JSONArray):List<AppRoute> {
        require(raw.length()<=300){"Слишком много карточек маршрутизации"}
        val seen=hashSetOf<String>()
        for(i in 0 until raw.length()){
            val card=raw.getJSONObject(i)
            val primary=card.getString("pkg")
            val extras=card.optJSONArray("apps")?:JSONArray()
            require(extras.length()<=100){"Слишком много приложений в карточке"}
            val packages=listOf(primary)+(0 until extras.length()).map{extras.getJSONObject(it).getString("pkg")}
            require(packages.all { it.length<=160&&pkg.matches(it)&&seen.add(it) }){"Неверные или повторяющиеся приложения"}
            require(card.optLong("server") in listOf(0L,AppRoutes.DIRECT)&&card.optLong("siteServer") in listOf(0L,AppRoutes.DIRECT) &&
                !card.optBoolean("enabled")&&!card.optBoolean("decrypt")&&!card.optBoolean("record") &&
                (card.optJSONArray("reserve")?.length()?:0)==0){"В копии карточек содержится активный или чужой сервер"}
        }
        val decoded=AppRoutes.decode(raw.toString())
        require(decoded.size==raw.length()){"Повреждённые карточки"}
        return portable(decoded)
    }

    internal fun merge(existing:List<AppRoute>, saved:List<AppRoute>):List<AppRoute> {
        val used=existing.flatMap{it.packages}.toMutableSet()
        val additions=portable(saved).filter{card->
            // An overlapping group is not split silently and existing policy is never overwritten.
            if(card.packages.any{it in used})false else{used.addAll(card.packages);true}
        }.map{c->c.copy(adSessions=c.packages.associateWith{AppAdScope.newEpoch()})}
        return AppRoutes.normalize(existing+additions)
    }

    class Restore internal constructor(private val engine:UceEngine,private val previous:List<AppRoute>,private val next:List<AppRoute>) {
        private var written=false
        private var committed=false
        private fun write(expected:List<AppRoute>,target:List<AppRoute>) {
            val ticket=AppRouteSaveQueue.submitQuick(engine.db,expected,target) {
                !VpnSessionManager.state.value.phase.occupies
            }?:throw IllegalStateException("Сначала завершите сохранение карточек")
            runBlocking{ticket.result.await().getOrThrow()}
            engine.changed()
        }
        fun apply() {
            if(previous==next)return
            write(previous,next);written=true
        }
        fun commit(){committed=true}
        fun rollback(){if(written&&!committed){write(next,previous);written=false}}
    }

    @JvmStatic fun prepare(context:Context,raw:JSONArray):Restore {
        require(!VpnSessionManager.state.value.phase.occupies){"Сначала отключите VPN перед восстановлением"}
        val saved=validate(raw)
        val engine=UceEngine.get(context)
        val old=AppRoutes.load(engine.db)
        return Restore(engine,old,merge(old,saved))
    }
}
