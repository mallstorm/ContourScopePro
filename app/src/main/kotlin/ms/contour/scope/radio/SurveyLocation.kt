package ms.contour.scope.radio

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.*
import android.os.Bundle
import android.os.Looper
import android.os.SystemClock
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.coroutines.resume

fun Context.allowed(permission: String) = checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED
val locationPermissions = arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)

@SuppressLint("MissingPermission")
suspend fun currentFix(ctx: Context, requireNew: Boolean = false): Location? = withTimeoutOrNull(16_000) {
    if (!locationPermissions.any(ctx::allowed)) return@withTimeoutOrNull null
    val manager = ctx.getSystemService(LocationManager::class.java) ?: return@withTimeoutOrNull null
    val requestedAt = SystemClock.elapsedRealtimeNanos()
    val providers = listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)
        .filter { runCatching { manager.isProviderEnabled(it) }.getOrDefault(false) }
    val cached = if (requireNew) null else providers.mapNotNull { runCatching { manager.getLastKnownLocation(it) }.getOrNull() }
        .filter { validFixTime(it.elapsedRealtimeNanos, SystemClock.elapsedRealtimeNanos(), null) }
        .minByOrNull { if (it.hasAccuracy()) it.accuracy else Float.MAX_VALUE }
    if (cached != null || providers.isEmpty()) return@withTimeoutOrNull cached
    suspendCancellableCoroutine { cont ->
        val listener = object : LocationListener {
            override fun onLocationChanged(location: Location) {
                if (!validFixTime(location.elapsedRealtimeNanos, SystemClock.elapsedRealtimeNanos(), requestedAt.takeIf { requireNew })) return
                if (!location.latitude.isFinite() || !location.longitude.isFinite() || location.latitude !in -90.0..90.0 || location.longitude !in -180.0..180.0) return
                runCatching { manager.removeUpdates(this) }
                if (cont.isActive) cont.resume(location)
            }
            override fun onProviderEnabled(provider: String) {}
            override fun onProviderDisabled(provider: String) {}
            @Deprecated("Legacy callback") override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) {}
        }
        var registered = false
        providers.forEach {
            if (runCatching { manager.requestLocationUpdates(it, 0L, 0f, listener, Looper.getMainLooper()) }.isSuccess) registered = true
        }
        cont.invokeOnCancellation { runCatching { manager.removeUpdates(listener) } }
        if (!registered && cont.isActive) cont.resume(null)
    }
}


/** Elapsed realtime, not wall clock: reject stale/future fixes; explicit refresh accepts only fixes produced since the request. */
internal fun validFixTime(fix: Long, now: Long, request: Long?): Boolean =
    fix > 0 && now >= fix && now - fix <= 30_000_000_000L && (request == null || fix >= request)
