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
};
struct SmartDnsDomainPolicy {std::string provider_id,doh_url;std::vector<std::string> domains;};
struct TunnelOptions {
    std::string interface_name,guid;
    std::string gateway4="198.18.0.1/30",gateway6="fd89:434f:4e54::1/126";
    std::string doh_url;
    GatewayProfile dns_exit;
    bool allow_direct_default=false,allow_direct_dns=false;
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
void validate_tunnel_options(const TunnelOptions& options);
// Pure config builder for Xray >= 26.12.22; does not install a driver or start a tunnel.
Json tunnel_config(const TunnelOptions& options);
}
