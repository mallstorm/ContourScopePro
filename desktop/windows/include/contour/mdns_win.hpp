#pragma once
#include "contour/lan_win.hpp"
#include <functional>
#include "contour/mdns_wire.hpp"
namespace contour {
struct MdnsPeer{std::string responder;DnsSdService service;};
struct MdnsDiscovery{std::vector<MdnsPeer> services;unsigned responses=0,rejected=0;};
MdnsDiscovery discover_mdns(const LanScope& scope,std::stop_token stop={},std::function<bool()> owner={});
// Owned loopback fixture only; no production arbitrary target selection.
MdnsDiscovery mdns_loopback_fixture(unsigned short port,std::stop_token stop={},std::function<bool()> owner={});
}
