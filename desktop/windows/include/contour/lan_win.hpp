#pragma once
#include "contour/lan_plan.hpp"
#include "contour/platform.hpp"
namespace contour {
std::vector<LanScope> local_lan_scopes();
// Read ARP/ND cache without sending traffic.
Report diagnose_neighbors(const std::string& route,std::stop_token stop={},Progress progress={});
// Explicit selected on-link private IPv4 subnet, max /24: ARP/cache, not proof of active services.
Report discover_lan(const LanScope& scope,const std::string& route,std::stop_token stop={},Progress progress={});
// One explicit localhost or verified private on-link IPv4 target, at most 64 TCP ports.
Report diagnose_ports(const std::string& target,const std::vector<unsigned short>& ports,const std::string& route,std::stop_token stop={},Progress progress={});
}
