#pragma once
#include "subscription.hpp"
#include <stop_token>
namespace contour {
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop={});
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop={});
}
