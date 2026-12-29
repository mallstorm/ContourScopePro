#pragma once
#include "gateway.hpp"
#include <functional>
namespace contour {
struct ProcessRouteCard {
    std::string executable; // Canonical absolute DOS path supplied by the Windows selector.
    std::optional<GatewayProfile> exit; // no value = explicitly block
    std::vector<std::string> domains; // empty for process-only rules
    bool tcp_only=false; // local SOCKS engines without UDP association: explicit UDP deny
    std::vector<GatewayProfile> reserves; // nonempty only when explicitly enabled; primary remains preferred
    std::string private_namespace; // verified Tor=onion, I2P=i2p; never a generic server exit
    unsigned rotation_seconds=0; // opt-in TCP-only stable pool; bound before Xray config
    bool score_best=false;
    std::string card_id; // optional opaque stored routing-card ID, never a profile URI
};
struct SmartDnsDomainPolicy {std::string provider_id,doh_url;std::vector<std::string> domains;std::string transport="doh";unsigned short local_dns_port=0;};
bool smart_dns_uses_bridge(const SmartDnsDomainPolicy& policy) noexcept;
struct TunnelOptions {
    std::string interface_name,guid;
    std::string gateway4="198.18.0.1/30",gateway6="fd89:434f:4e54::1/126";
    std::string doh_url;
    GatewayProfile dns_exit;
    bool allow_direct_default=false,allow_direct_dns=false;
    bool system_common_dns=false; // Only explicitly direct default; no generic encrypted DNS bypass.
    // Runtime-only, derived in elevated host from exact physical adapter, never parsed from request.
    std::vector<std::string> runtime_system_dns;
    std::string runtime_egress_interface;
    unsigned short runtime_system_dns_port=53;
    std::optional<GatewayProfile> default_exit; // unknown process: block by default
    std::vector<ProcessRouteCard> cards;
    std::vector<SmartDnsDomainPolicy> smart_dns;
    std::vector<std::string> internal_direct; // only validated own bundled module paths, prevents recirculation
};
std::string normalize_process_route_path(std::string path);
std::string normalize_route_domain(std::string domain);
std::string normalize_card_domain(std::string domain);
std::string private_domain_namespace(const std::string& domain);
std::vector<std::string> service_domains(const std::string& preset);
// Profiles requiring alternate native transport are deduplicated by the validated configuration.
std::vector<GatewayProfile> tunnel_bridge_profiles(const TunnelOptions& options);
TunnelOptions tunnel_bind_bridge(const TunnelOptions& options,const std::string& executable,const std::vector<GatewayProfile>& local_exits);
struct CardPoolPlan {
    std::vector<GatewayProfile> profiles;
    unsigned rotation_seconds=0;
    bool score_best=false;
    std::vector<std::string> card_ids;
};
bool valid_card_rotation(unsigned seconds) noexcept;
bool valid_route_card_id(const std::string& id) noexcept;
struct CardPoolRating {
    unsigned score=0;
    long long median_ms=-1;
    std::uint64_t successes=0,checks=0;
    bool eligible=false;
};
struct CardPoolTelemetry {
    std::vector<std::string> card_ids;
    unsigned rotation_seconds=0;
    bool score_best=false;
    std::size_t count=0;
    std::optional<std::size_t> preferred;
    std::vector<CardPoolRating> ratings;
};
// Strict bounded schema, only opaque card IDs, ordinals and measured numeric facts.
Json encode_card_pool_telemetry(const std::vector<CardPoolTelemetry>& pools);
std::vector<CardPoolTelemetry> decode_card_pool_telemetry(const Json& json);
std::vector<CardPoolPlan> tunnel_card_pools(const TunnelOptions& options);
// Requires one independently verified authenticated local SOCKS endpoint per pool.
// Internal paths are canonical owned Xray/sing-box modules, not from the user request.
TunnelOptions tunnel_bind_card_pools(const TunnelOptions& options,const std::vector<GatewayProfile>& local_exits,const std::vector<std::string>& internal_paths);
void validate_tunnel_options(const TunnelOptions& options);
// Pure config builder for Xray >= 26.12.22; does not install a driver or start a tunnel.
struct RouteTrafficGroup {
    std::vector<std::string> card_ids,tags; // tags remain private to the native host
};
struct RouteTrafficRow {
    std::vector<std::string> card_ids;
    std::optional<std::uint64_t> uplink,downlink,up_per_sec,down_per_sec;
};
void merge_route_traffic_groups(std::vector<RouteTrafficGroup>& groups,const std::vector<std::string>& shared_cards={});
Json encode_route_traffic(const std::vector<RouteTrafficRow>& rows);
std::vector<RouteTrafficRow> decode_route_traffic(const Json& wire);
class RouteTrafficAccumulator {
    struct Previous{std::vector<std::pair<std::uint64_t,std::uint64_t>> raw;std::uint64_t tick=0;};
    std::vector<RouteTrafficGroup> groups_;std::vector<Previous> previous_;
public:
    explicit RouteTrafficAccumulator(std::vector<RouteTrafficGroup> groups);
    std::vector<RouteTrafficRow> observe(const std::string& raw,std::uint64_t tick);
};
// Optional native-only private metrics listener. No raw stats endpoint in the ordinary plan.
void add_private_route_metrics(Json& config,unsigned short port,const std::string& password);
Json tunnel_config(const TunnelOptions& options,std::vector<RouteTrafficGroup>* traffic=nullptr);
}
