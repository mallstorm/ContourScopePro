#pragma once
#include "contour/lan_plan.hpp"
#include "contour/iptv.hpp"
#include "contour/platform.hpp"
namespace contour {
std::vector<LanScope> local_lan_scopes();
// Exact current on-link private IPv4 source; no routed or ambiguous path.
bool lan_endpoint_onlink(const LanScope&,const std::string& ip)noexcept;
std::string router_local_source(const std::string& host);
Report diagnose_multicast(const LanScope& scope,const std::vector<MulticastEndpoint>& groups,const std::string& route,std::stop_token stop={},Progress progress={});
// Read ARP/ND cache without sending traffic.
Report diagnose_neighbors(const std::string& route,std::stop_token stop={},Progress progress={});
// Explicit selected on-link private IPv4 subnet, max /24: ARP/cache, not proof of active services.
Report discover_lan(const LanScope& scope,const std::string& route,std::stop_token stop={},Progress progress={});
// One explicit localhost or verified private on-link IPv4 target, at most 64 TCP ports.
Report diagnose_ports(const std::string& target,const std::vector<unsigned short>& ports,const std::string& route,std::stop_token stop={},Progress progress={},const std::optional<LanScope>& approved_scope={});
// Explicit authorized public endpoint or literal loopback local control. Never confirms outside vantage.
Report diagnose_exposure(const ExposureTarget&,const std::vector<unsigned short>& ports,const std::string& route,std::stop_token stop={},Progress progress={});
}
