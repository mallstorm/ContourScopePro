#pragma once
#include "contour/lan_plan.hpp"
#include "contour/platform.hpp"
namespace contour {
// Read-only local observation. No DNS lookup, packet, external IP or route change.
struct NetworkScopeSnapshot {
    std::vector<Adapter> adapters;
    std::vector<LanScope> scopes;
    std::vector<LanScopeReceipt> lan;std::vector<LanGatewayRoute> gateway_routes;bool gateway_inventory_complete=false;
    std::string route_digest;
    std::vector<std::string> default_interfaces;
    bool profile_available=false;
    std::uint64_t observed_ms=0;std::string observed_when;
    std::string scope_digest(const LanScope& s)const;
    bool owns_exact_scope(const LanScope&)const noexcept;
    bool has_local_socket_source(const std::string& ip)const noexcept;
};
std::string network_interface_guid(unsigned index);
NetworkScopeSnapshot observe_network_scope(bool include_route_table=true) noexcept;
}
