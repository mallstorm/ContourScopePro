#pragma once
#include "domain.hpp"
#include <string_view>
namespace contour {
struct LanScope {std::string name,source;int prefix=0;unsigned interface_index=0;bool hardware=false,gateway=false,egress=false;std::uint64_t default_metric=UINT64_MAX;std::string guid;};
// Prefer the physical interface used by the effective/default route, while retaining all explicitly selectable private scopes.
// Opaque network receipt. The key binds exact interface GUID/source/prefix; the
// digest additionally binds observed NLM network, adapter addresses/DNS/gateway.
struct LanGatewayRoute {std::string key,address;std::uint64_t metric=UINT64_MAX;bool operator==(const LanGatewayRoute&)const=default;};
// Passive route-table next hop for this exact physical IPv4 scope. Equal best
// metrics with different hops, invalid/virtual scopes and off-link hops are unknown.
std::optional<std::string> lan_gateway_address(const LanScope&,const std::vector<LanGatewayRoute>&);
// The explicit bounded action is narrower than passive display of the original prefix.
bool lan_guided_target(const LanScope&,std::string_view target) noexcept;
struct LanScopeReceipt {std::string key,digest;bool operator==(const LanScopeReceipt&)const=default;};
std::string lan_scope_receipt_key(const LanScope&);
std::string network_receipt_material(std::string_view digest,std::string_view session,std::uint64_t epoch,std::uint64_t generation);
bool current_network_receipt(std::string_view completed,std::string_view current,bool complete,bool observed_change);
bool lan_observed_drift_requires_stop(bool initial_profile_known,bool same_profile,bool exact_scope_present,bool route_epoch_changed) noexcept;
bool current_lan_receipt(const LanScopeReceipt& completed,const LanScopeReceipt& current,bool complete,bool observed_change);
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
