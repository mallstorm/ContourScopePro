package ms.contour.scope;

import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Keeps the imported policy useful without silently broadening a full VPN into a direct bypass. */
final class XrayImportedRouting {
    private XrayImportedRouting() {}

    static void append(JSONArray result, JSONObject fallback, JSONArray imported, JSONArray outbounds,
                       JSONArray balancers, JSONArray originalInbounds, String localTag) throws Exception {
        Map<String,String> protocols = new HashMap<>();
        Set<String> duplicateTags = new HashSet<>();
        for (int i = 0; i < outbounds.length(); i++) {
            JSONObject row = outbounds.optJSONObject(i);
            if (row == null) continue;
            String tag = row.optString("tag", "");
            if (tag.isEmpty()) continue;
            if (protocols.put(tag, row.optString("protocol", "")) != null) duplicateTags.add(tag);
        }
        if (!duplicateTags.isEmpty()) throw new IllegalArgumentException("В Xray JSON повторяются теги выходов");
        // If a profile declared exactly one traffic inbound, its tag can unambiguously be mapped
        // to the private Contour SOCKS ingress. With several inbounds we must not merge their policies.
        String originalTag = soleTrafficInbound(originalInbounds);
        List<Object> remainder = new ArrayList<>();
        if (imported != null) for (int i = 0; i < imported.length(); i++) {
            Object value = imported.get(i);
            if (!(value instanceof JSONObject)) { remainder.add(value); continue; }
            JSONObject rule = new JSONObject(value.toString());
            // The marker is reserved for the compiler-generated fallback.
            if (XrayConfigBuilder.FALLBACK_RULE_TAG.equals(rule.optString("ruleTag"))) rule.remove("ruleTag");
            value = new JSONObject(rule.toString());
            JSONArray tags = rule.optJSONArray("inboundTag");
            boolean scoped = tags != null && tags.length() > 0;
            boolean matches = !scoped || contains(tags, localTag);
            boolean mapped = false;
            if (!matches && originalTag != null && contains(tags, originalTag)) {
                // Preserve the original rule for its other tagged ingress; only the one known local
                // mapping is applied to user traffic, avoiding accidental cross-inbound permission.
                rule.put("inboundTag", new JSONArray().put(localTag));
                matches = true;
                mapped = true;
            }
            if (matches && safeTarget(rule, protocols, balancers)) {
                if (!scoped) {
                    rule.put("inboundTag", new JSONArray().put(localTag));
                    // The original global rule is kept below; do not duplicate its identifier.
                    rule.remove("ruleTag");
                }
                result.put(rule);
                // Preserve a global rule for internally generated DNS/outbound traffic as well.
                if (mapped) rule.remove("ruleTag");
                if (!scoped || mapped) remainder.add(value);
            } else remainder.add(value);
        }
        result.put(fallback);
        for (Object value : remainder) result.put(value);
    }

    private static boolean contains(JSONArray array, String tag) {
        for (int i = 0; i < array.length(); i++) if (tag.equals(array.optString(i))) return true;
        return false;
    }

    private static String soleTrafficInbound(JSONArray source) {
        if (source == null) return null;
        String tag = null;
        int count = 0;
        for (int i = 0; i < source.length(); i++) {
            JSONObject row = source.optJSONObject(i);
            if (row == null) continue;
            String protocol = row.optString("protocol");
            if (!"socks".equals(protocol) && !"http".equals(protocol) && !"mixed".equals(protocol) && !"tun".equals(protocol)) continue;
            count++;
            tag = row.optString("tag", "");
        }
        return count == 1 && tag != null && !tag.isEmpty() ? tag : null;
    }

    private static boolean safeTarget(JSONObject rule, Map<String,String> protocols, JSONArray balancers) {
        String outbound = rule.optString("outboundTag", "");
        String balancer = rule.optString("balancerTag", "");
        if (!outbound.isEmpty()) return balancer.isEmpty() && safeProtocol(protocols.get(outbound));
        if (balancer.isEmpty() || balancers == null) return false;
        for (int i = 0; i < balancers.length(); i++) {
            JSONObject item = balancers.optJSONObject(i);
            if (item == null || !balancer.equals(item.optString("tag"))) continue;
            JSONArray selectors = item.optJSONArray("selector");
            if (selectors == null || selectors.length() == 0) return false;
            boolean any = false;
            for (int j = 0; j < selectors.length(); j++) {
                String prefix = selectors.optString(j, "");
                if (prefix.isEmpty()) return false;
                boolean matched = false;
                for (Map.Entry<String,String> candidate : protocols.entrySet()) {
                    if (!candidate.getKey().startsWith(prefix)) continue;
                    if (!safeProtocol(candidate.getValue())) return false;
                    matched = true;
                }
                if (!matched) return false;
                any = true;
            }
            String fallback = item.optString("fallbackTag", "");
            return any && (fallback.isEmpty() || safeProtocol(protocols.get(fallback)));
        }
        return false;
    }

    private static boolean safeProtocol(String protocol) {
        if (protocol == null) return false;
        switch (protocol) {
            case "blackhole": case "vless": case "vmess": case "trojan": case "shadowsocks":
            case "socks": case "http": case "wireguard": case "hysteria": case "hysteria2": return true;
            default: return false;
        }
    }
}
