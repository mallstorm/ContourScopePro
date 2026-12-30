#pragma once
#include "contour/lan_win.hpp"
#include "contour/device_links.hpp"
#include <functional>
namespace contour {
struct GatewayIgd {DeviceUrl descriptor;std::string type;};
struct GatewayIdentity {std::string type,name,manufacturer,model;};
struct GatewayWebReceipt {std::string scheme,host;unsigned short port=0;unsigned status=0;bool html=false,login=false;bool openable()const noexcept{return html||login;}};
GatewayIdentity gateway_parse_igd_description(std::string_view xml,const GatewayIgd&);
std::vector<GatewayIgd> gateway_discover_igd(const LanScope&,const std::string& gateway,std::stop_token,std::function<bool()> owner);
GatewayIdentity gateway_read_igd(const LanScope&,const std::string& gateway,const GatewayIgd&,std::stop_token,std::function<bool()> owner);
GatewayWebReceipt gateway_probe_web(const LanScope&,const std::string& gateway,bool https,std::stop_token,std::function<bool()> owner);
// Only independent owned loopback fixtures, never used by UI or production discovery.
std::vector<GatewayIgd> gateway_igd_loopback_fixture(unsigned short port,std::stop_token={},std::function<bool()> owner={});
GatewayIdentity gateway_read_igd_loopback_fixture(const GatewayIgd&,std::stop_token={},std::function<bool()> owner={});
GatewayWebReceipt gateway_web_loopback_fixture(unsigned short port,bool https,std::stop_token={},std::function<bool()> owner={});
}
