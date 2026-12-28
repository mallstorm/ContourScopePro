#pragma once
#include "domain.hpp"
namespace contour {
struct LanScope {std::string name,source;int prefix=0;unsigned interface_index=0;bool hardware=false,gateway=false,egress=false;std::uint64_t default_metric=UINT64_MAX;};
// Prefer the physical interface used by the effective/default route, while retaining all explicitly selectable private scopes.
void prioritize_lan_scopes(std::vector<LanScope>& scopes);
bool private_lan_ipv4(std::uint32_t address);
Subnet4 lan_scan_subnet(const LanScope& scope);
std::vector<std::string> lan_scan_targets(const LanScope& scope);
bool lan_scope_contains(const LanScope& scope,const std::string& ipv4);
std::vector<unsigned short> parse_port_list(const std::string& input);
// Explicit owned endpoint, no URL/CIDR/private-name expansion. Loopback is a local control only.
struct ExposureTarget {std::string host;bool literal=false;bool local_control=false;};
ExposureTarget parse_exposure_target(const std::string& host);
std::vector<std::string> exposure_addresses(const ExposureTarget&,const std::vector<std::string>& resolved,std::size_t port_count);
}
