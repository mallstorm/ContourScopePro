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
// Only globally routable canonical IPv4 literals are eligible for automatic public-source probes.
bool public_source_ipv4(const std::string& host);
struct SubscriptionReceipt {std::size_t added=0,duplicates=0,invalid=0;};
}
