#pragma once
#include "gateway.hpp"
#include <functional>
#include <stop_token>
namespace contour {
inline constexpr std::size_t source_list_entries=20000,source_list_bytes=4*1024*1024,source_total_entries=60000,source_total_bytes=64*1024*1024;
struct SubscriptionPlan {
    std::vector<std::string> uris;
    std::size_t invalid=0,duplicates=0,truncated=0;
};
// Accept supported share links, newline lists and strict Base64/URL-safe Base64 of such lists.
// This parser does not make network requests.
SubscriptionPlan parse_subscription(std::string text);
// Registry lists may contain bare host:port records; unsupported records are counted.
SubscriptionPlan parse_source_list(std::string text,const std::string& protocol);
// Shared bounded dispatch, actual scanner + offline capacity fixture. Each index belongs to exactly one supplied lane.
struct SourceDispatchStats {std::size_t completed=0,peak_native=0,peak_modern=0;bool cancelled=false;};
SourceDispatchStats dispatch_source_lanes(const std::vector<std::size_t>& native,const std::vector<std::size_t>& modern,
    std::size_t native_budget,std::size_t modern_budget,const std::function<bool()>& paused,
    const std::function<bool(bool,std::size_t)>& allowed,const std::function<void(std::size_t,bool)>& work,std::stop_token stop={});
// Public-source probes accept only verified global IPv4/IPv6 and bounded DNS names.
bool public_source_ipv4(const std::string& host);
bool public_source_ipv6(const std::string& host);
bool public_source_hostname(const std::string& host);
std::string choose_public_source_address(const std::vector<std::string>& addresses);
std::string pinned_source_uri(GatewayProfile profile,const std::string& literal);
struct SubscriptionReceipt {std::size_t added=0,duplicates=0,invalid=0;};
}
