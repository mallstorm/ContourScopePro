package ms.contour.scope.uce

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject

/** Device-local, bounded sampling history, independent of status/rating/latency checks and backups. */
internal object ServerSpeedHistory {
    private const val PREFS = "uce_speed_samples"
    private const val SAMPLES = "samples"
    private const val TOTAL_LIMIT = 90
    private const val SERVER_LIMIT = 3

    private data class Entry(val serverId: Long, val sample: DownloadSample)
    private fun prefs(context: Context) = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    @Synchronized
    fun latest(context: Context, serverId: Long): List<DownloadSample> =
        read(context).filter { it.serverId == serverId }.take(SERVER_LIMIT).map { it.sample }

    @Synchronized
    fun record(context: Context, serverId: Long, sample: DownloadSample): List<DownloadSample> {
        val existing = read(context)
        var sameServerCount = 0
        val entries = (listOf(Entry(serverId, sample)) + existing)
            .filter { it.serverId != serverId || ++sameServerCount <= SERVER_LIMIT }
            .take(TOTAL_LIMIT)
        val raw = JSONArray()
        for ((id, item) in entries) {
            raw.put(JSONObject().put("serverId", id).put("bytes", item.bytes).put("nanos", item.nanos)
                .put("end", item.end.name).put("at", item.measuredAt))
        }
        prefs(context).edit().putString(SAMPLES, raw.toString()).apply()
        return entries.filter { it.serverId == serverId }.map { it.sample }
    }

    private fun read(context: Context): List<Entry> {
        val raw = prefs(context).getString(SAMPLES, null) ?: return emptyList()
        val array = runCatching { JSONArray(raw) }.getOrNull() ?: return emptyList()
        return (0 until minOf(array.length(), TOTAL_LIMIT)).mapNotNull { i ->
            val item = array.optJSONObject(i) ?: return@mapNotNull null
            val id = item.optLong("serverId", -1)
            val bytes = item.optInt("bytes", -1)
            val nanos = item.optLong("nanos", -1)
            val at = item.optLong("at", -1)
            val end = DownloadEnd.entries.firstOrNull { it.name == item.optString("end") } ?: return@mapNotNull null
            if (id <= 0 || bytes !in 0..SPEED_SAMPLE_BYTES || nanos < 0 || at <= 0 ||
                (end == DownloadEnd.COMPLETE) != (bytes == SPEED_SAMPLE_BYTES)) return@mapNotNull null
            Entry(id, DownloadSample(bytes, nanos, end, at))
        }
    }
}
