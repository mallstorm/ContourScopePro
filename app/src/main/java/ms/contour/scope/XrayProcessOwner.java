package ms.contour.scope;

import android.net.ConnectivityManager;
import android.os.Build;
import java.net.InetSocketAddress;

/** Shared Android UID lookup for the HEV-backed general VPN and direct-Xray app routes. */
public final class XrayProcessOwner {
    private XrayProcessOwner() { }

    public static int find(ConnectivityManager cm, boolean udp, String sourceIp, long sourcePort,
                           String destinationIp, long destinationPort) {
        if (Build.VERSION.SDK_INT < 29 || cm == null || sourceIp == null || destinationIp == null
            || sourcePort < 0 || sourcePort > 65535 || destinationPort < 0 || destinationPort > 65535) return -1;
        try {
            return cm.getConnectionOwnerUid(udp ? 17 : 6,
                new InetSocketAddress(sourceIp, (int)sourcePort), new InetSocketAddress(destinationIp, (int)destinationPort));
        } catch (Exception e) { return -1; }
    }
}
