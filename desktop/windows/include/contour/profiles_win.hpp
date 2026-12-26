#pragma once
#include "gateway.hpp"
#include "subscription.hpp"
#include "store.hpp"
namespace contour {
struct SavedProfile {std::string protocol,host;unsigned short port{};};
std::vector<SavedProfile> saved_profiles(const Store& store);
bool save_profile(Store& store,const std::string& uri);
GatewayProfile load_profile(const Store& store,std::size_t index);
void remove_profile(Store& store,std::size_t index);
SubscriptionReceipt import_profiles(Store& store,const SubscriptionPlan& plan);
}
