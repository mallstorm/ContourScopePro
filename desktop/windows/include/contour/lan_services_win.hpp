#pragma once
#include "contour/lan_win.hpp"
#include <functional>
namespace contour {
struct MdnsDiscovery;struct WsDiscovery;
// Only bounded numeric responder and fixed protocol metadata. No URI, name, model,
// credential, history, advertised query/path or implied open-port proof.
struct LanServiceDeclaration {std::string ip,protocol;unsigned short port=0;bool operator==(const LanServiceDeclaration&)const=default;};
std::vector<LanServiceDeclaration> lan_service_declarations(const MdnsDiscovery&,const WsDiscovery&,const LanScope* scope);
Report diagnose_lan_services(const LanScope&,const std::string& route,std::stop_token={},Progress={},std::vector<LanServiceDeclaration>* declarations=nullptr,std::function<bool()> owner={});
}
