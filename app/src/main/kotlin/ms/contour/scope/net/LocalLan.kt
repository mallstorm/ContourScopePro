package ms.contour.scope.net

import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.LinkProperties
import android.net.LinkAddress
import java.net.Inet4Address
import java.net.Inet6Address
import java.net.InetAddress

internal data class LocalLan(val network: Network, val address: InetAddress, val prefix: Int, val ethernet: Boolean,
    val ipv6Available: Boolean = address is Inet6Address, val gateway: InetAddress? = null,
    val interfaceName: String = "", val linkSignature: List<String> = emptyList(), val linkAddresses: List<LinkAddress> = emptyList()) {
    val ownIp: String get() = address.hostAddress.orEmpty()
    val gatewayIp: String? get() = gateway?.hostAddress
    val manageableGateway: String? get() = gatewayIp?.takeIf { LocalDiscoveryPolicy.gatewayV4(ownIp, prefix, it) }
    val extendedSupported get() = address is Inet4Address && prefix in 16..30 && LocalDiscoveryPolicy.ipv4(ownIp)?.let(LocalDiscoveryPolicy::privateV4) == true
    val extendedScopeDescription get() = if(prefix<24) "только локальный блок /24 внутри сети /$prefix" else "локальная сеть /$prefix"
    fun onLink(raw: String): Boolean {
        if (LocalDiscoveryPolicy.ipv4(raw) != null) return LocalDiscoveryPolicy.sameV4(ownIp, prefix, raw)
        if (':' !in raw || raw.length > 100) return false
        val literal = raw.substringBefore('%')
        if (literal.any { it !in "0123456789abcdefABCDEF:." } || ('%' in raw && raw.substringAfter('%') != interfaceName && raw.substringAfter('%').any { !it.isDigit() })) return false
        val peer = runCatching { InetAddress.getByName(literal) }.getOrNull() as? Inet6Address ?: return false
        if (peer.isAnyLocalAddress || peer.isMulticastAddress || peer.isLoopbackAddress) return false
        return linkAddresses.any { it.address is Inet6Address && LocalDiscoveryPolicy.samePrefix(it.address.address, peer.address, it.prefixLength) }
    }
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

internal fun localLinkSignature(props: LinkProperties): List<String> =
    (listOf("interface:${props.interfaceName.orEmpty()}") +
        props.linkAddresses.map { "address:${it.address.hostAddress}/${it.prefixLength}" } +
        props.routes.map { "route:${it.destination}|${it.gateway?.hostAddress.orEmpty()}|${it.`interface`.orEmpty()}" } +
        props.dnsServers.map { "dns:${it.hostAddress}" }).sorted()

internal fun findLocalLan(cm: ConnectivityManager): LocalLan? {
    val active = cm.activeNetwork ?: return null
    val caps = cm.getNetworkCapabilities(active) ?: return null
    fun lan(network: Network): LocalLan? {
        val info = cm.getNetworkCapabilities(network) ?: return null
        val ethernet = info.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
        if (info.hasTransport(NetworkCapabilities.TRANSPORT_VPN) ||
            !(ethernet || info.hasTransport(NetworkCapabilities.TRANSPORT_WIFI))) return null
        val props = cm.getLinkProperties(network) ?: return null
        val iface = props.interfaceName?.takeIf { it.isNotBlank() } ?: return null
        val addresses = props.linkAddresses.filter {
            !it.address.isLoopbackAddress && !it.address.isAnyLocalAddress && !it.address.isMulticastAddress
        }
        val ipv4 = addresses.filter { it.address is Inet4Address && !it.address.isLinkLocalAddress }
        if (ipv4.size > 1) return null
        val address = ipv4.singleOrNull()
            ?: addresses.firstOrNull { it.address is Inet6Address && !it.address.isLinkLocalAddress }
            ?: addresses.firstOrNull { it.address is Inet6Address } ?: return null
        val gateways = props.routes.filter { it.isDefaultRoute && (it.`interface` == null || it.`interface` == iface) }
            .mapNotNull { it.gateway }
            .filter { !it.isAnyLocalAddress && !it.isLoopbackAddress && !it.isMulticastAddress &&
                ((it is Inet4Address && address.address is Inet4Address) || (it is Inet6Address && address.address is Inet6Address)) }
            .distinct()
        return LocalLan(network, address.address, address.prefixLength, ethernet, addresses.any { it.address is Inet6Address },
            gateways.singleOrNull(), iface, localLinkSignature(props), addresses.toList())
    }
    if (!caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return lan(active)
    val wifi = caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
    val ethernet = caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
    if (caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) && !wifi && !ethernet) return null
    @Suppress("DEPRECATION")
    val available = cm.allNetworks.mapNotNull(::lan)
    return when {
        wifi || ethernet -> available.filter { (it.ethernet && ethernet) || (!it.ethernet && wifi) }.singleOrNull()
        else -> available.singleOrNull()
    }
}
