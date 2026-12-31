#pragma once
#include "contour/lan_win.hpp"
#include "contour/device_links.hpp"
#include <functional>
namespace contour {
// A fresh passive observation must have started after the explicit Open approval.
inline bool gateway_open_sample_current(std::uint64_t serial,std::uint64_t after_serial,std::uint64_t observed,std::uint64_t requested,std::uint64_t now,bool route_stable)noexcept{return route_stable&&serial>after_serial&&requested&&observed>=requested&&now>=observed&&now-observed<=4500&&now-requested<=10000;}
struct GatewayIgd {DeviceUrl descriptor;std::string type;};
struct GatewayIdentity {std::string type,name,manufacturer,model;};
struct GatewayWebReceipt {std::string scheme,host;unsigned short port=0;unsigned status=0;bool html=false,login=false;bool openable()const noexcept{return html||login;}};
inline bool device_web_proof_matches(const GatewayWebReceipt& proof,const std::string& host,unsigned short port,bool https)noexcept{return port&&proof.host==host&&proof.port==port&&proof.scheme==(https?"https":"http");}
GatewayIdentity gateway_parse_igd_description(std::string_view xml,const GatewayIgd&);
std::vector<GatewayIgd> gateway_discover_igd(const LanScope&,const std::string& gateway,std::stop_token,std::function<bool()> owner);
GatewayIdentity gateway_read_igd(const LanScope&,const std::string& gateway,const GatewayIgd&,std::stop_token,std::function<bool()> owner);
GatewayWebReceipt gateway_probe_web(const LanScope&,const std::string& gateway,bool https,std::stop_token,std::function<bool()> owner);
// Exact selected physical on-link device root; independent of actual gateway identity.
GatewayWebReceipt device_probe_web(const LanScope&,const std::string& host,unsigned short port,bool https,std::stop_token,std::function<bool()> owner);
// Only independent owned loopback fixtures, never used by UI or production discovery.
std::vector<GatewayIgd> gateway_igd_loopback_fixture(unsigned short port,std::stop_token={},std::function<bool()> owner={});
GatewayIdentity gateway_read_igd_loopback_fixture(const GatewayIgd&,std::stop_token={},std::function<bool()> owner={});
GatewayWebReceipt gateway_web_loopback_fixture(unsigned short port,bool https,std::stop_token={},std::function<bool()> owner={});
GatewayWebReceipt device_web_loopback_fixture(const std::string& host,unsigned short port,bool https,std::stop_token={},std::function<bool()> owner={});
}
