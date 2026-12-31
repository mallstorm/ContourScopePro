package ms.contour.scope.network

import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities

/** Evidence identity for an unambiguous Android underlay; never changes device routing. */
object PhysicalNetwork {
    private val transports = listOf(NetworkCapabilities.TRANSPORT_WIFI, NetworkCapabilities.TRANSPORT_CELLULAR,
        NetworkCapabilities.TRANSPORT_ETHERNET)
    fun eligible(cm: ConnectivityManager, n: Network, validatedOnly: Boolean): Boolean =
        cm.getNetworkCapabilities(n)?.let { c ->
            !c.hasTransport(NetworkCapabilities.TRANSPORT_VPN) &&
                (if (validatedOnly) c.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
                 else c.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET))
        } == true

    fun select(cm: ConnectivityManager, validatedOnly: Boolean): Network? {
        val active = cm.activeNetwork
        if (active != null) {
            if (eligible(cm, active, validatedOnly)) return active
            // No substitution of another interface when Android reports an actual non-VPN default.
            if (cm.getNetworkCapabilities(active)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) != true) return null
        } else return null
        val physical = cm.allNetworks.filter { eligible(cm, it, true) }
        if (physical.size == 1) return physical.single()
        val caps = active?.let(cm::getNetworkCapabilities) ?: return null
        return physical.filter { n ->
            val nc = cm.getNetworkCapabilities(n)
            transports.any { t -> caps.hasTransport(t) && nc?.hasTransport(t) == true }
        }.singleOrNull()
    }

    fun key(cm: ConnectivityManager, n: Network): String {
        val link = cm.getLinkProperties(n) ?: return ""
        val caps = cm.getNetworkCapabilities(n) ?: return ""
        return "${n.networkHandle}:${transports.filter(caps::hasTransport).joinToString(",")}:${link.interfaceName}:" +
            "${link.dnsServers.joinToString { it.hostAddress.orEmpty() }}:${link.linkAddresses.joinToString()}:${link.routes.joinToString()}"
    }
}
