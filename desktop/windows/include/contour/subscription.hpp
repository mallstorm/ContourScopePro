#pragma once
#include "gateway.hpp"
namespace contour {
struct SubscriptionPlan {
    std::vector<std::string> uris;
    std::size_t invalid=0,duplicates=0,truncated=0;
};
// Accept supported share links, newline lists and strict Base64/URL-safe Base64 of such lists.
// This parser does not make network requests.
SubscriptionPlan parse_subscription(std::string text);
// Registry lists may contain bare host:port records; unsupported records are counted.
SubscriptionPlan parse_source_list(std::string text,const std::string& protocol);
// Public-source probes accept only verified global IPv4/IPv6 and bounded DNS names.
bool public_source_ipv4(const std::string& host);
bool public_source_ipv6(const std::string& host);
bool public_source_hostname(const std::string& host);
std::string choose_public_source_address(const std::vector<std::string>& addresses);
std::string pinned_source_uri(GatewayProfile profile,const std::string& literal);
struct SubscriptionReceipt {std::size_t added=0,duplicates=0,invalid=0;};
}
