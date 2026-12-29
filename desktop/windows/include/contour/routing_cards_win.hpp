#pragma once
#include "contour/dns_health.hpp"
#include "profiles_win.hpp"
#include "tunnel_plan.hpp"
namespace contour {
enum class CardMode { blocked, direct, server, smart_dns, dpi, tor, i2p };
struct RoutingCard {
    std::string id,name;
    std::vector<std::string> executables,domains;
    CardMode mode=CardMode::blocked;
    std::string profile_id,provider_id;
    std::vector<std::string> reserve;
    bool enabled=true,auto_reserve=false;
    unsigned rotation_seconds=0;
    bool score_best=false;
    std::string dns_transport="doh"; // old encrypted cards implicitly DoH
};
std::string new_card_id();
std::vector<CustomDnsProfile> load_custom_dns_profiles(const Store& store);
CustomDnsProfile save_custom_dns_profile(Store& store,CustomDnsProfile profile);
void delete_custom_dns_profile(Store& store,const std::string& id);
std::vector<RoutingCard> routing_cards(const Store& store);
void save_routing_card(Store& store,RoutingCard card);
void delete_routing_card(Store& store,const std::string& id);
// Compile currently available exits. Unavailable Tor/I2P/DPI must be rejected, never silently direct.
Json make_tunnel_request(const Store& store,const std::string& fallback,const std::string& default_profile_id,const std::string& dns,bool dns_via_default,unsigned short dpi_port=0,unsigned short tor_port=0,unsigned short i2p_port=0);
TunnelOptions compile_routing_cards(const Store& store,TunnelOptions base,const Json& dns_registry);
}
