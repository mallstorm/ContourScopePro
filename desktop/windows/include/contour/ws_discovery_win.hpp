#pragma once
#include "contour/device_links.hpp"
#include "contour/lan_win.hpp"
#include <functional>
namespace contour {
struct WsAnnouncement{std::string responder,endpoint,types;std::vector<DeviceUrl> xaddrs;};
std::string ws_probe(std::string_view message_id,bool modern);
std::vector<WsAnnouncement> ws_probe_matches(std::string_view xml,std::string_view sender,std::string_view expected_id,bool modern);
struct WsDiscovery{std::vector<WsAnnouncement> devices;unsigned responses=0,rejected=0;};
WsDiscovery discover_ws_devices(const LanScope&,std::stop_token={},std::function<bool()> owner={});
WsDiscovery ws_loopback_fixture(unsigned short port,std::stop_token={},std::function<bool()> owner={});
}
