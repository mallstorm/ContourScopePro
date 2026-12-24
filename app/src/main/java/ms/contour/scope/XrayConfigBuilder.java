package ms.contour.scope;

import org.json.JSONArray;
import org.json.JSONObject;

import java.net.InetAddress;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** Produces a locked-down single-profile Xray configuration for the ContourScope TUN. */
public final class XrayConfigBuilder {
    /** Local SOCKS port of the embedded core. 10808 by default; another free port is chosen when it is taken (v2rayNG uses the same default). */
    public static volatile int SOCKS_PORT = 10808;

    public static int chooseSocksPort() {
        try (java.net.ServerSocket probe = new java.net.ServerSocket()) {
            probe.setReuseAddress(true);
            probe.bind(new java.net.InetSocketAddress("127.0.0.1", 10808));
            SOCKS_PORT = 10808;
        } catch (Exception busy) {
            try (java.net.ServerSocket any = new java.net.ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) { SOCKS_PORT = any.getLocalPort(); }
            catch (Exception ignored) { SOCKS_PORT = 10808; }
        }
        return SOCKS_PORT;
    }
    public static final String SOCKS_TAG = "contour-socks";
    public static final String DNS_TAG = "contour-dns";
    public static final String PROXY_TAG = "contour-proxy";
    public static final String FALLBACK_RULE_TAG = "contour-selected-exit";
    public static final String RESOLVER_TAG = "contour-dns-resolver";

    public static final class ConfigResult {
        public String json;
        public String profileName;
        public String profileType;
        public String endpoint;
        public int hostsCount;
        public String transportSummary;
    }

    private XrayConfigBuilder() { }

    public static ConfigResult build(String rawProfile, Map<String,List<InetAddress>> overrides) throws Exception {
        XrayProfileParser.ParsedProfile parsed = XrayProfileParser.parse(rawProfile);
        JSONObject root;
        if (parsed.fullConfig != null) root = normalizeFullConfig(new JSONObject(parsed.fullConfig.toString()), overrides);
        else root = baseConfig(new JSONObject(parsed.outbound.toString()), overrides);
        JSONArray compiledOutbounds = root.getJSONArray("outbounds");
        for (int i = 0; i < compiledOutbounds.length(); i++) {
            JSONObject outbound = compiledOutbounds.optJSONObject(i);
            if (outbound != null) XrayTlsPolicy.normalizeOutbound(outbound);
        }
        ConfigResult result = new ConfigResult();
        result.json = root.toString();
        result.profileName = parsed.name; result.profileType = parsed.type; result.endpoint = parsed.endpoint;
        result.hostsCount = overrides == null ? 0 : overrides.size();
        result.transportSummary = safeTransportSummary(root);
        return result;
    }

    /** Local-only configuration: traffic leaves directly, but passes the app for hosts rules and capture. */
    public static ConfigResult buildDirect(Map<String,List<InetAddress>> overrides) throws Exception {
        JSONObject freedom = new JSONObject();
        freedom.put("protocol", "freedom");
        freedom.put("settings", new JSONObject().put("domainStrategy", "UseIP"));
        JSONObject root = baseConfig(freedom, overrides);
        ConfigResult result = new ConfigResult();
        result.json = root.toString();
        result.profileName = "Без сервера"; result.profileType = "direct"; result.endpoint = "";
        result.hostsCount = overrides == null ? 0 : overrides.size();
        result.transportSummary = "protocol=freedom";
        return result;
    }

    private static JSONObject baseConfig(JSONObject proxy, Map<String,List<InetAddress>> overrides) throws Exception {
        proxy.put("tag", PROXY_TAG);
        JSONObject root = new JSONObject();
        root.put("log", new JSONObject().put("loglevel", "warning"));
        root.put("dns", dnsConfig(tcpOnly(proxy) ? tcpOnlyDns() : null, overrides));
        root.put("inbounds", new JSONArray().put(socksInbound()));
        JSONArray outbounds = new JSONArray();
        outbounds.put(proxy);
        outbounds.put(dnsOutbound());
        outbounds.put(new JSONObject().put("tag", "contour-direct").put("protocol", "freedom"));
        outbounds.put(new JSONObject().put("tag", "contour-block").put("protocol", "blackhole"));
        root.put("outbounds", outbounds);
        root.put("routing", routingConfig(null, PROXY_TAG, outbounds, null, root.getJSONObject("dns").optString("tag")));
        return root;
    }

    /** HTTP-прокси и локальный ретранслятор не передают UDP, поэтому обычный DNS через них не работает. */
    private static boolean tcpOnly(JSONObject proxy) {
        if ("http".equals(proxy.optString("protocol"))) return true;
        if (!"socks".equals(proxy.optString("protocol"))) return false;
        JSONObject settings = proxy.optJSONObject("settings");
        JSONArray servers = settings == null ? null : settings.optJSONArray("servers");
        JSONObject first = servers == null ? null : servers.optJSONObject(0);
        return first != null && "127.0.0.1".equals(first.optString("address"));
    }

    private static JSONObject tcpOnlyDns() throws Exception {
        return new JSONObject().put("servers", new JSONArray().put("https://1.1.1.1/dns-query").put("https://8.8.8.8/dns-query"));
    }

    private static JSONObject normalizeFullConfig(JSONObject root, Map<String,List<InetAddress>> overrides) throws Exception {
        JSONArray source = root.optJSONArray("outbounds");
        if (source == null || source.length() == 0) throw new IllegalArgumentException("В Xray JSON отсутствует рабочий outbound");
        JSONObject selected = XrayProfileParser.findProxyOutbound(source);
        String mainTag = selected.optString("tag", "").trim();
        if (mainTag.length() == 0 || DNS_TAG.equals(mainTag)) mainTag = PROXY_TAG;
        selected.put("tag", mainTag);

        JSONArray outbounds = new JSONArray();
        outbounds.put(selected);
        for (int i = 0; i < source.length(); i++) {
            JSONObject item = source.optJSONObject(i); if (item == null || item == selected) continue;
            if (DNS_TAG.equals(item.optString("tag"))) continue;
            outbounds.put(item);
        }
        outbounds.put(dnsOutbound());
        JSONArray originalInbounds = root.optJSONArray("inbounds");
        root.put("outbounds", outbounds);
        root.put("inbounds", new JSONArray().put(socksInbound()));
        root.put("dns", dnsConfig(root.optJSONObject("dns"), overrides));
        root.put("routing", routingConfig(root.optJSONObject("routing"), mainTag, outbounds, originalInbounds, root.getJSONObject("dns").optString("tag")));
        if (!root.has("log")) root.put("log", new JSONObject().put("loglevel", "warning"));
        return root;
    }

    private static JSONObject socksInbound() throws Exception {
        JSONObject settings = new JSONObject();
        settings.put("auth", "noauth"); settings.put("udp", true); settings.put("ip", "127.0.0.1");
        JSONObject sniffing = new JSONObject();
        sniffing.put("enabled", true);
        sniffing.put("destOverride", new JSONArray().put("http").put("tls").put("quic"));
        sniffing.put("routeOnly", false);
        JSONObject inbound = new JSONObject();
        inbound.put("tag", SOCKS_TAG); inbound.put("listen", "127.0.0.1"); inbound.put("port", SOCKS_PORT);
        inbound.put("protocol", "socks"); inbound.put("settings", settings); inbound.put("sniffing", sniffing);
        return inbound;
    }

    private static JSONObject dnsOutbound() throws Exception {
        // Mirrors v2rayNG's embedded-core configuration: the DNS outbound delegates to
        // Xray's built-in DNS module and must not force a non-standard combined network value.
        return new JSONObject().put("tag", DNS_TAG).put("protocol", "dns");
    }

    private static JSONObject dnsConfig(JSONObject existing, Map<String,List<InetAddress>> overrides) throws Exception {
        JSONObject dns = existing == null ? new JSONObject() : new JSONObject(existing.toString());
        JSONObject hosts = dns.optJSONObject("hosts"); if (hosts == null) hosts = new JSONObject();
        if (overrides != null) {
            for (Map.Entry<String,List<InetAddress>> entry : overrides.entrySet()) {
                List<InetAddress> addresses = entry.getValue(); if (addresses == null || addresses.isEmpty()) continue;
                if (addresses.size() == 1) hosts.put(entry.getKey(), addresses.get(0).getHostAddress());
                else { JSONArray values = new JSONArray(); for (InetAddress address : addresses) values.put(address.getHostAddress()); hosts.put(entry.getKey(), values); }
            }
        }
        dns.put("hosts", hosts);
        if (dns.optString("tag", "").isEmpty()) dns.put("tag", RESOLVER_TAG);
        if (!dns.has("servers")) dns.put("servers", new JSONArray().put("1.1.1.1").put("8.8.8.8").put("2606:4700:4700::1111"));
        if (!dns.has("queryStrategy")) dns.put("queryStrategy", "UseIP");
        if (!dns.has("disableCache")) dns.put("disableCache", false);
        return dns;
    }

    /** DNS interception first, then eligible imported rules, then the selected-profile fallback.
     * A general VPN remains a full tunnel: direct-only/ambiguous imported rules do not silently
     * become system-wide bypasses. Direct routing belongs to the existing explicit UI modes.
     */
    private static JSONObject routingConfig(JSONObject existing, String mainTag, JSONArray outbounds,
                                            JSONArray originalInbounds, String resolverTag) throws Exception {
        JSONObject routing = existing == null ? new JSONObject() : new JSONObject(existing.toString());
        JSONArray oldRules = routing.optJSONArray("rules");
        JSONArray rules = new JSONArray();
        JSONObject dnsRule = new JSONObject();
        dnsRule.put("type", "field"); dnsRule.put("inboundTag", new JSONArray().put(SOCKS_TAG));
        dnsRule.put("network", "tcp,udp"); dnsRule.put("port", "53"); dnsRule.put("outboundTag", DNS_TAG);
        rules.put(dnsRule);
        if (RESOLVER_TAG.equals(resolverTag)) {
            rules.put(new JSONObject().put("type", "field").put("inboundTag", new JSONArray().put(RESOLVER_TAG))
                .put("outboundTag", mainTag));
        }
        JSONObject allRule = new JSONObject();
        allRule.put("type", "field"); allRule.put("ruleTag", FALLBACK_RULE_TAG); allRule.put("inboundTag", new JSONArray().put(SOCKS_TAG)); allRule.put("outboundTag", mainTag);
        XrayImportedRouting.append(rules, allRule, oldRules, outbounds,
            routing.optJSONArray("balancers"), originalInbounds, SOCKS_TAG);
        routing.put("domainStrategy", routing.optString("domainStrategy", "IPIfNonMatch"));
        routing.put("rules", rules);
        return routing;
    }
    /** Locate the selected exit even after imported rules, capture and split rules have been inserted. */
    public static String selectedExit(JSONArray rules) {
        for (int i = 0; i < rules.length(); i++) {
            JSONObject row = rules.optJSONObject(i);
            if (row != null && FALLBACK_RULE_TAG.equals(row.optString("ruleTag")))
                return row.optString("outboundTag", PROXY_TAG);
        }
        // Compatibility with a configuration generated by a previous release.
        for (int i = 0; i < rules.length(); i++) {
            JSONObject row = rules.optJSONObject(i); if (row == null) continue;
            JSONArray tags = row.optJSONArray("inboundTag");
            if (tags != null && tags.length() == 1 && SOCKS_TAG.equals(tags.optString(0)) &&
                !row.has("port") && !row.has("network") && !row.has("domain") && !row.has("ip") &&
                !row.has("process") && !row.has("source") && !row.has("sourcePort") && !row.has("protocol"))
                return row.optString("outboundTag", PROXY_TAG);
        }
        return PROXY_TAG;
    }

    /** Non-secret profile description used by diagnostics. */
    private static String safeTransportSummary(JSONObject root) {
        try {
            JSONObject proxy = XrayProfileParser.findProxyOutbound(root.getJSONArray("outbounds"));
            String protocol = proxy.optString("protocol", "unknown");
            JSONObject stream = proxy.optJSONObject("streamSettings");
            String network = stream == null ? "default" : stream.optString("network", "tcp");
            String security = stream == null ? "none" : stream.optString("security", "none");
            StringBuilder out = new StringBuilder();
            out.append("protocol=").append(protocol).append(", network=").append(network).append(", security=").append(security);

            JSONObject settings = proxy.optJSONObject("settings");
            if (settings != null) {
                JSONArray vnext = settings.optJSONArray("vnext");
                if (vnext != null && vnext.length() > 0) {
                    JSONArray users = vnext.optJSONObject(0) == null ? null : vnext.optJSONObject(0).optJSONArray("users");
                    JSONObject user = users == null ? null : users.optJSONObject(0);
                    if (user != null && user.optString("flow", "").length() > 0) out.append(", flow=").append(user.optString("flow"));
                }
                JSONArray servers = settings.optJSONArray("servers");
                JSONObject server = servers == null ? null : servers.optJSONObject(0);
                if (server != null && server.optString("flow", "").length() > 0) out.append(", flow=").append(server.optString("flow"));
            }

            if (stream != null && "tls".equalsIgnoreCase(security)) {
                JSONObject tls = stream.optJSONObject("tlsSettings");
                if (tls != null) {
                    appendSafe(out, "sni", tls.optString("serverName", ""));
                    appendSafe(out, "fp", tls.optString("fingerprint", ""));
                    if (tls.optBoolean("allowInsecure", false)) out.append(", insecure=true");
                    if (tls.optString("echConfigList", "").length() > 0) out.append(", ech=present");
                }
            } else if (stream != null && "reality".equalsIgnoreCase(security)) {
                JSONObject reality = stream.optJSONObject("realitySettings");
                if (reality != null) {
                    appendSafe(out, "sni", reality.optString("serverName", ""));
                    appendSafe(out, "fp", reality.optString("fingerprint", ""));
                    if (reality.optString("publicKey", "").length() > 0) out.append(", pbk=present");
                    if (reality.optString("shortId", "").length() > 0) out.append(", sid=present");
                    if (reality.optString("mldsa65Verify", "").length() > 0) out.append(", pqv=present");
                }
            }

            if (stream != null && "grpc".equalsIgnoreCase(network)) {
                JSONObject grpc = stream.optJSONObject("grpcSettings");
                if (grpc != null) {
                    appendSafe(out, "service", grpc.optString("serviceName", ""));
                    appendSafe(out, "authority", grpc.optString("authority", ""));
                }
            } else if (stream != null && "ws".equalsIgnoreCase(network)) {
                JSONObject ws = stream.optJSONObject("wsSettings");
                if (ws != null) appendSafe(out, "path", ws.optString("path", ""));
            } else if (stream != null && "h2".equalsIgnoreCase(network)) {
                JSONObject h2 = stream.optJSONObject("httpSettings");
                if (h2 != null) appendSafe(out, "path", h2.optString("path", ""));
            } else if (stream != null && "xhttp".equalsIgnoreCase(network)) {
                JSONObject xhttp = stream.optJSONObject("xhttpSettings");
                if (xhttp != null) {
                    appendSafe(out, "path", xhttp.optString("path", ""));
                    appendSafe(out, "mode", xhttp.optString("mode", ""));
                    if (xhttp.has("extra")) out.append(", extra=present");
                }
            }
            return out.toString();
        } catch (Exception e) {
            return "transport=unavailable";
        }
    }

    private static void appendSafe(StringBuilder out, String key, String value) {
        if (value != null && value.trim().length() > 0) out.append(", ").append(key).append("=").append(value.trim());
    }

}
