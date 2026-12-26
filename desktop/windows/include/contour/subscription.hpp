#pragma once
#include "gateway.hpp"
namespace contour {
struct SubscriptionPlan {
    std::vector<std::string> uris;
    std::size_t invalid=0,duplicates=0;
};
// Accept supported share links, newline lists and strict Base64/URL-safe Base64 of such lists.
// This parser does not make network requests.
SubscriptionPlan parse_subscription(std::string text);
struct SubscriptionReceipt {std::size_t added=0,duplicates=0,invalid=0;};
}
