#pragma once
#include "gateway.hpp"
#include "subscription.hpp"
#include "store.hpp"
namespace contour {
struct SavedProfile {std::string protocol,host;unsigned short port{};std::string id;};
std::vector<SavedProfile> saved_profiles(const Store& store);
bool save_profile(Store& store,const std::string& uri);
GatewayProfile load_profile(const Store& store,std::size_t index);
std::string load_profile_uri_by_id(const Store& store,const std::string& id);
GatewayProfile load_profile_by_id(const Store& store,const std::string& id);
std::string profile_id(const GatewayProfile& profile);
void remove_profile(Store& store,std::size_t index);
void remove_profile_by_id(Store& store,const std::string& id);
SubscriptionReceipt import_profiles(Store& store,const SubscriptionPlan& plan);
}
