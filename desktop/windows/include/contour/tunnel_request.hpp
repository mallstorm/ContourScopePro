#pragma once
#include "contour/tunnel_plan.hpp"
#include <functional>
namespace contour {
// Semantic request received over the authenticated local pipe. No Xray JSON,
// executable arguments, arbitrary routes / interfaces or system commands.
using ProcessVerifier=std::function<std::string(const std::string&)>;
using LocalModuleVerifier=std::function<std::string(const std::string&,unsigned short)>;
TunnelOptions parse_tunnel_request(const Json& request,const Json& dns_registry,const std::string& interface_name,const std::string& guid,const ProcessVerifier& process,const LocalModuleVerifier& module);
}
