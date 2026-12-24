package ms.contour.scope;

/** A shared transport normalization for resolver settings used inside either Xray tunnel. */
public final class XrayDnsPolicy {
    private XrayDnsPolicy() { }

    public static String insideTunnel(String raw) {
        // Xray's +local scheme goes around the router, contrary to "DNS inside the VPN".
        // Preserve the protocol, endpoint, path, and the user's resolver selection.
        return raw == null ? "" : raw.trim().replace("+local://", "://");
    }
}
