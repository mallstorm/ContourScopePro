#pragma once
#include "contour/lan_win.hpp"
#include <functional>
namespace contour {
struct MdnsDiscovery;struct WsDiscovery;
inline constexpr std::uint64_t lan_service_max_age_ms=180000;
inline std::uint64_t lan_service_draft_after_navigation(std::uint64_t expires,bool in_editor)noexcept{return expires&&!in_editor?1:expires;}
inline bool lan_service_draft_current(std::uint64_t expires,std::uint64_t now)noexcept{return !expires||(expires>1&&now<=expires);}
inline bool lan_service_receipt_current(std::uint64_t observed,std::uint64_t now,std::uint64_t approved_view,std::uint64_t current_view)noexcept{return observed&&now>=observed&&now-observed<=lan_service_max_age_ms&&approved_view==current_view;}
// Only bounded numeric responder and fixed protocol metadata. No URI, name, model,
// credential, history, advertised query/path or implied open-port proof.
struct LanServiceDeclaration {std::string ip,protocol;unsigned short port=0;bool operator==(const LanServiceDeclaration&)const=default;};
std::vector<LanServiceDeclaration> lan_service_declarations(const MdnsDiscovery&,const WsDiscovery&,const LanScope* scope);
Report diagnose_lan_services(const LanScope&,const std::string& route,std::stop_token={},Progress={},std::vector<LanServiceDeclaration>* declarations=nullptr,std::function<bool()> owner={});
}
