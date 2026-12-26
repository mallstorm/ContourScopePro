#pragma once
#include "gateway.hpp"
namespace contour {
struct ProcessRouteCard {
    std::string executable; // Canonical absolute DOS path supplied by the Windows selector.
    std::optional<GatewayProfile> exit; // no value = explicitly block
};
struct TunnelOptions {
    std::string interface_name,guid;
    std::string gateway4="198.18.0.1/30",gateway6="fd89:434f:4e54::1/126";
    std::string doh_url;
    GatewayProfile dns_exit;
    std::optional<GatewayProfile> default_exit; // unknown process: block by default
    std::vector<ProcessRouteCard> cards;
};
std::string normalize_process_route_path(std::string path);
// Pure config builder for Xray >= 26.12.22; does not install a driver or start a tunnel.
Json tunnel_config(const TunnelOptions& options);
}
