package ms.contour.scope.uce

import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities

/** A scan binds only its own native DNS and sockets; never switches the Android-wide default network. */
internal class ScanNetworkBinding(private val cm: ConnectivityManager, val network: Network) {
    val dialer = ProxyDialer(network::getAllByName) { network.socketFactory.createSocket() }
    fun available(): Boolean = cm.getNetworkCapabilities(network)?.let {
        !it.hasTransport(NetworkCapabilities.TRANSPORT_VPN) && it.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
    } == true
    val label: String get() = cm.getNetworkCapabilities(network)?.let {
        when {
            it.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> "Прямо · Wi-Fi"
            it.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> "Прямо · мобильная сеть"
            it.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> "Прямо · Ethernet"
            else -> "Прямо · физическая сеть"
        }
    } ?: "Прямая сеть исчезла"

    companion object {
        fun select(cm: ConnectivityManager): ScanNetworkBinding? {
            val active = cm.activeNetwork
            fun eligible(n: Network) = ScanNetworkBinding(cm, n).available()
            if (active != null && eligible(active)) return ScanNetworkBinding(cm, active)
            val physical = cm.allNetworks.filter(::eligible)
            if (physical.size == 1) return ScanNetworkBinding(cm, physical.single())
            val caps = active?.let(cm::getNetworkCapabilities) ?: return null
            val transports = listOf(NetworkCapabilities.TRANSPORT_WIFI, NetworkCapabilities.TRANSPORT_CELLULAR, NetworkCapabilities.TRANSPORT_ETHERNET)
            val matching = physical.filter { n ->
                val nc = cm.getNetworkCapabilities(n)
                transports.any { t -> caps.hasTransport(t) && nc?.hasTransport(t) == true }
            }
            // Do not guess when Android reports multiple underlying networks.
            return matching.singleOrNull()?.let { ScanNetworkBinding(cm, it) }
        }
    }
}
