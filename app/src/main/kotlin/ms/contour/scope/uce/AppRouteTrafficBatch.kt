package ms.contour.scope.uce

/** Packet callbacks accumulate counters, never emit a Compose-visible StateFlow per new connection. */
internal class AppRouteTrafficBatch {
    private val counts = LinkedHashMap<String, Int>()
    private var unknown = 0
    @Synchronized fun record(ids: List<String>?) {
        if (ids == null) unknown = add(unknown,1)
        else ids.forEach { counts[it] = add(counts[it] ?: 0,1) }
    }
    @Synchronized fun reset() { counts.clear(); unknown = 0 }
    @Synchronized fun drain() = Delta(counts.toMap(), unknown).also { counts.clear(); unknown = 0 }
    data class Delta(val counts: Map<String, Int>, val unknown: Int) {
        fun merge(state: AppRoutesState, valid: Set<String>, bytes: Map<String, Pair<Long, Long>>, recording: AppRecording?): AppRoutesState {
            val changed = (counts.keys + bytes.keys).intersect(valid)
            return state.copy(unknown = add(state.unknown, unknown), recording = recording ?: state.recording,
                traffic = state.traffic + changed.associateWith { id ->
                    val old = state.traffic[id] ?: AppTraffic()
                    val transfer = bytes[id]
                    old.copy(connections = add(old.connections, counts[id] ?: 0), up = old.up + (transfer?.first ?: 0L),
                        down = old.down + (transfer?.second ?: 0L))
                })
        }
    }
    companion object {
        private fun add(a: Int, b: Int) = (a.toLong() + b.toLong()).coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
    }
}
