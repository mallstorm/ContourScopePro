package ms.contour.scope.uce

/** Each core exit returns resetting deltas, so it must be sampled exactly once.
 * Cards sharing a tag deliberately receive the same shared volume; WARP totals
 * are per tag, not the sum of those duplicated card volumes. */
internal object AppRouteExitStats {
    data class Samples(val cards: Map<String, Pair<Long, Long>>, val warp: Map<String, Pair<Long, Long>>)
    fun collect(exitPackages: Map<String,List<String>>, warpTags:Set<String>,
                query:(String)->Pair<Long,Long>?): Samples {
        val cards=HashMap<String,Pair<Long,Long>>()
        val warp=HashMap<String,Pair<Long,Long>>()
        exitPackages.forEach { (tag,packages) ->
            val used=query(tag) ?: return@forEach
            val (up,down)=used
            if(tag in warpTags)warp[tag]=used
            if(up>0 || down>0)packages.forEach { id ->
                val old=cards[id]
                cards[id]=((old?.first ?: 0L)+up) to ((old?.second ?: 0L)+down)
            }
        }
        return Samples(cards,warp)
    }
}
