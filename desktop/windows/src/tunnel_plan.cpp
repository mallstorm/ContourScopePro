#include "contour/tunnel_plan.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void invalid(const char* what){throw std::invalid_argument(what);}
std::string lower(std::string value){for(auto& c:value)if(static_cast<unsigned char>(c)<128)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;}
bool uuid(const std::string& s){if(s.size()!=36)return false;for(std::size_t i=0;i<s.size();++i){if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!std::isxdigit(static_cast<unsigned char>(s[i])))return false;}return true;}
Json tagged(const GatewayProfile& p,const std::string& tag){auto out=p.outbound();out["tag"]=tag;return out;}
std::string addr4(const std::string& value){const auto slash=value.find('/');if(slash==std::string::npos)invalid("IPv4 gateway prefix required");auto subnet=Subnet4::parse(value);if(subnet.prefix!=30||subnet.address==subnet.network()||subnet.address==subnet.network()+3)invalid("IPv4 gateway must be usable /30");return value.substr(0,slash);}
std::string addr6(const std::string& value){const auto slash=value.find('/');if(slash==std::string::npos)invalid("IPv6 gateway prefix required");auto subnet=Subnet6::parse(value);if(subnet.prefix!=126)invalid("IPv6 gateway /126 required");return value.substr(0,slash);}
}
std::string normalize_process_route_path(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    if(path.size()<8||path.size()>1024||!std::isalpha(static_cast<unsigned char>(path[0]))||path[1]!=':'||path[2]!='/'||!lower(path).ends_with(".exe"))invalid("Absolute executable path required");
    if(std::any_of(path.begin(),path.end(),[](unsigned char c){return c<32||c==127||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|';}))invalid("Invalid executable path");
    if(path.find(':',2)!=std::string::npos||path.find("//")!=std::string::npos||path.find("/../")!=std::string::npos||path.find("/./")!=std::string::npos)invalid("Noncanonical executable path");
    return path; // Case preserved because Xray's process path matching is case-sensitive.
}
Json tunnel_config(const TunnelOptions& o){
    if(o.interface_name.empty()||o.interface_name.size()>32||!std::all_of(o.interface_name.begin(),o.interface_name.end(),[](unsigned char c){return std::isalnum(c)||c=='-'||c=='_';})||!uuid(o.guid))invalid("Invalid tunnel identity");
    auto dns4=addr4(o.gateway4),dns6=addr6(o.gateway6);
    // Do not allow plain DNS unless it is a separate explicitly configured feature.
    const auto dns=Url::parse(o.doh_url);
    if(!dns.secure()||o.doh_url.find('#')!=std::string::npos||dns.path=="/")invalid("An explicit HTTPS DoH endpoint is required");
    if(o.dns_exit.protocol=="direct")invalid("Strict tunnel requires protected DNS exit");
    if(o.cards.size()>128)invalid("Too many application routes");
    Json out=Json::array({Json{{"tag","deny"},{"protocol","freedom"},{"settings",{{"firewall",Json::array({Json{{"action","block"},{"delay","0"}}})}}}},tagged(o.dns_exit,"dns-exit"),Json{{"tag","system-dns"},{"protocol","dns"}}});
    Json rules=Json::array({Json{{"type","field"},{"inboundTag",Json::array({"dns-internal"})},{"outboundTag","dns-exit"}},Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"port",53},{"outboundTag","system-dns"}}});
    std::set<std::string> unique;std::size_t index=0;
    for(const auto& card:o.cards){
        auto path=normalize_process_route_path(card.executable);if(!unique.insert(lower(path)).second)invalid("Duplicate application route");
        auto tag="deny";std::string chosen=tag;
        if(card.exit){chosen="app-"+std::to_string(++index);out.push_back(tagged(*card.exit,chosen));}
        rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"process",Json::array({path})},{"outboundTag",chosen}});
    }
    std::string fallback="deny";if(o.default_exit){if(o.default_exit->protocol=="direct")invalid("Unknown-process traffic cannot silently bypass strict tunnel");fallback="default-exit";out.push_back(tagged(*o.default_exit,fallback));}
    rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"outboundTag",fallback}});
    Json settings={{"name",o.interface_name},{"desc","Contour Scope Pro"},{"guid",o.guid},{"mtu",1500},{"gateway",Json::array({o.gateway4,o.gateway6})},{"dns",Json::array({dns4,dns6})},{"autoSystemRoutingTable",Json::array({"0.0.0.0/0","::/0"})},{"autoOutboundsInterface","auto"},{"autoSystemWfpBlockLeak",Json::array({"all","dns","misconfigtun"})}};
    return {{"log",{{"loglevel","none"}}},{"dns",{{"tag","dns-internal"},{"servers",Json::array({o.doh_url})}}},{"inbounds",Json::array({Json{{"tag","tun"},{"protocol","tun"},{"settings",settings}}})},{"outbounds",out},{"routing",{{"domainStrategy","AsIs"},{"rules",rules}}}};
}
}
