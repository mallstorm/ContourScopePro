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
enum class LanServiceTransport {unknown,tcp,udp};
struct LanServiceDeclaration {std::string ip,protocol;unsigned short port=0;LanServiceTransport transport=LanServiceTransport::unknown;bool operator==(const LanServiceDeclaration&)const=default;};
inline bool lan_service_selected(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return port&&declaration.ip==host&&declaration.port==port;}
inline bool lan_tcp_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return declaration.transport==LanServiceTransport::tcp&&lan_service_selected(declaration,host,port);}
inline bool lan_snmp_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return port!=5353&&declaration.transport==LanServiceTransport::udp&&lan_service_selected(declaration,host,port)&&declaration.protocol=="SNMP";}
inline bool lan_mqtt_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port,bool tls)noexcept{return lan_tcp_draft_allowed(declaration,host,port)&&(declaration.protocol=="MQTT"||(declaration.protocol=="MQTT TLS"&&tls));}
inline bool lan_telnet_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return lan_tcp_draft_allowed(declaration,host,port)&&declaration.protocol=="Telnet";}
inline bool lan_rtsp_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return lan_tcp_draft_allowed(declaration,host,port)&&declaration.protocol=="RTSP";}
inline bool lan_vnc_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return lan_tcp_draft_allowed(declaration,host,port)&&declaration.protocol=="VNC";}
inline bool lan_ssh_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port)noexcept{return lan_tcp_draft_allowed(declaration,host,port)&&declaration.protocol=="SSH";}
inline bool lan_rdp_draft_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port,bool explicit_unconfirmed)noexcept{return explicit_unconfirmed?(port==3389||port==3390):lan_tcp_draft_allowed(declaration,host,port)&&declaration.protocol=="RDP";}
inline bool lan_device_web_allowed(const LanServiceDeclaration& declaration,const std::string& host,unsigned short port,bool https,bool manual)noexcept{
    if(manual)return port==(https?443:80);
    if(!lan_tcp_draft_allowed(declaration,host,port))return false;
    return declaration.protocol==(https?"HTTPS":"HTTP")||declaration.protocol=="WS-Discovery HTTP"||declaration.protocol=="WS-Discovery HTTPS";
}
inline bool lan_guided_start_available(bool started,bool current,bool ready)noexcept{return !started&&current&&ready;}
inline bool lan_rdp_owner_current(bool visible,bool stable_route,bool exact_scope,bool same_ticket,std::uint64_t expires,std::uint64_t now)noexcept{return visible&&stable_route&&exact_scope&&same_ticket&&expires>1&&now<=expires;}
std::vector<LanServiceDeclaration> lan_service_declarations(const MdnsDiscovery&,const WsDiscovery&,const LanScope* scope);
Report diagnose_lan_services(const LanScope&,const std::string& route,std::stop_token={},Progress={},std::vector<LanServiceDeclaration>* declarations=nullptr,std::function<bool()> owner={});
}
