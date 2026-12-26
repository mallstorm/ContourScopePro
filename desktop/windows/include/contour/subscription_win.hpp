#pragma once
#include "subscription.hpp"
#include <stop_token>
namespace contour {
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop={});
}
