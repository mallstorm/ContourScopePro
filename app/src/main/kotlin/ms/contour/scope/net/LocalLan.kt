package ms.contour.scope.net

import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import java.net.Inet4Address
import java.net.Inet6Address
import java.net.InetAddress

internal data class LocalLan(val network: Network, val address: InetAddress, val prefix: Int, val ethernet: Boolean,
    val ipv6Available: Boolean = address is Inet6Address) {
    val description get() = if (ethernet) "Ethernet" else "Wi-Fi"
    val subnet get() = if (address is Inet4Address) ipv4Subnet(address.address, prefix) else "IPv6 · ${address.hostAddress}/$prefix"
    // Discovery via multicast is supported for IPv6; never brute-force an IPv6 subnet.
    val scanSubnet get() = if (address is Inet4Address) ipv4Subnet(address.address, prefix.coerceAtLeast(24)) else ""
}

internal fun ipv4Subnet(address: ByteArray, prefix: Int): String {
    require(address.size == 4 && prefix in 0..32)
    val ip = address.fold(0L) { value, octet -> (value shl 8) + (octet.toInt() and 255) }
    val mask = if (prefix == 0) 0 else (0xffffffffL shl (32 - prefix)) and 0xffffffffL
    val start = ip and mask
    return (24 downTo 0 step 8).joinToString(".") { ((start shr it) and 255).toString() } + "/$prefix"
}

internal fun findLocalLan(cm: ConnectivityManager): LocalLan? {
    val active = cm.activeNetwork ?: return null
    val caps = cm.getNetworkCapabilities(active) ?: return null
    fun lan(network: Network): LocalLan? {
        val info = cm.getNetworkCapabilities(network) ?: return null
        val ethernet = info.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
        if (info.hasTransport(NetworkCapabilities.TRANSPORT_VPN) ||
            !(ethernet || info.hasTransport(NetworkCapabilities.TRANSPORT_WIFI))) return null
        val addresses = cm.getLinkProperties(network)?.linkAddresses.orEmpty().filter {
            !it.address.isLoopbackAddress && !it.address.isAnyLocalAddress && !it.address.isMulticastAddress
        }
        val address = addresses.firstOrNull { it.address is Inet4Address && !it.address.isLinkLocalAddress }
            ?: addresses.firstOrNull { it.address is Inet6Address && !it.address.isLinkLocalAddress }
            ?: addresses.firstOrNull { it.address is Inet6Address } ?: return null
        return LocalLan(network, address.address, address.prefixLength, ethernet, addresses.any { it.address is Inet6Address })
    }
    if (!caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return lan(active)
    val wifi = caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
    val ethernet = caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
    if (caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) && !wifi && !ethernet) return null
    @Suppress("DEPRECATION")
    val available = cm.allNetworks.mapNotNull(::lan)
    return when {
        wifi || ethernet -> available.firstOrNull { (it.ethernet && ethernet) || (!it.ethernet && wifi) }
        else -> available.singleOrNull()
    }
}
