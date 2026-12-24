package ms.contour.scope;

import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;

/** Compatibility for the Xray 26.7.28 certificate validation contract, shared by both VPN paths. */
public final class XrayTlsPolicy {
    private XrayTlsPolicy() {}

    public static void normalizeOutbound(JSONObject outbound) throws Exception {
        JSONObject stream = outbound.optJSONObject("streamSettings");
        if (stream == null) return;
        JSONObject tls = stream.optJSONObject("tlsSettings");
        if (tls == null) return;
        String pin = tls.optString("pinnedPeerCertSha256", "").trim();
        String oldChain = tls.optString("pinnedPeerCertificateChainSha256", "").trim();
        if (!oldChain.isEmpty() && pin.isEmpty())
            throw new IllegalArgumentException("Старый отпечаток цепочки TLS не совместим с новым Xray. Нужен SHA-256 сертификата (pcs).");
        if (!pin.isEmpty()) {
            List<String> checked = new ArrayList<>();
            for (String part : pin.split(",", -1)) {
                String value = part.trim().replace(":", "");
                if (!value.matches("(?i)[0-9a-f]{64}"))
                    throw new IllegalArgumentException("Некорректный отпечаток TLS pcs: требуется SHA-256 в hex.");
                checked.add(value);
            }
            tls.put("pinnedPeerCertSha256", String.join(",", checked));
            tls.remove("pinnedPeerCertificateChainSha256");
        }
        if (tls.optBoolean("allowInsecure", false)) {
            if (pin.isEmpty())
                throw new IllegalArgumentException("Xray 26.7.28 не поддерживает отключение проверки TLS. Исправьте сертификат или укажите проверенный SHA-256 (pcs).");
            // A valid explicitly supplied certificate pin replaces the obsolete skip-verification flag.
            tls.put("allowInsecure", false);
        }
    }
}
