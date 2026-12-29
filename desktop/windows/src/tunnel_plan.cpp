#include "contour/tunnel_plan.hpp"
#include "contour/dns_health.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <map>
#include <limits>
#include <initializer_list>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void invalid(const char* what){throw std::invalid_argument(what);}
std::string lower(std::string value){for(auto& c:value)if(static_cast<unsigned char>(c)<128)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;}
bool uuid(const std::string& s){if(s.size()!=36)return false;for(std::size_t i=0;i<s.size();++i){if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!std::isxdigit(static_cast<unsigned char>(s[i])))return false;}return true;}
Json tagged(const GatewayProfile& p,const std::string& tag){if(p.requires_singbox())invalid("Alternate core must be bound to a verified local gateway");auto out=p.outbound();out["tag"]=tag;return out;}
std::string addr4(const std::string& value){const auto slash=value.find('/');if(slash==std::string::npos)invalid("IPv4 gateway prefix required");auto subnet=Subnet4::parse(value);if(subnet.prefix!=30||subnet.address==subnet.network()||subnet.address==subnet.network()+3)invalid("IPv4 gateway must be usable /30");return Subnet4::text(subnet.network()+(subnet.address==subnet.network()+1?2:1));}
std::string addr6(const std::string& value){const auto slash=value.find('/');if(slash==std::string::npos)invalid("IPv6 gateway prefix required");auto subnet=Subnet6::parse(value);if(subnet.prefix!=126)invalid("IPv6 gateway /126 required");auto peer=subnet.network;peer[15]=static_cast<unsigned char>(peer[15]+(subnet.address[15]==peer[15]+1?2:1));return Subnet6::text(peer);}
}
std::string normalize_process_route_path(std::string path){
    std::replace(path.begin(),path.end(),'\\','/');
    if(path.size()<8||path.size()>1024||!std::isalpha(static_cast<unsigned char>(path[0]))||path[1]!=':'||path[2]!='/'||!lower(path).ends_with(".exe"))invalid("Absolute executable path required");
    if(std::any_of(path.begin(),path.end(),[](unsigned char c){return c<32||c==127||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|';}))invalid("Invalid executable path");
    if(path.find(':',2)!=std::string::npos||path.find("//")!=std::string::npos||path.find("/../")!=std::string::npos||path.find("/./")!=std::string::npos)invalid("Noncanonical executable path");
    return path; // Case preserved because Xray's process path matching is case-sensitive.
}
std::string normalize_route_domain(std::string domain){
    domain=lower(trim(std::move(domain)));if(domain.ends_with('.'))domain.pop_back();
    if(domain.size()>253||domain.find('.')==std::string::npos||domain.empty())invalid("Explicit domain required");
    std::size_t from=0;bool alpha=false;
    for(std::size_t i=0;i<=domain.size();++i){
        if(i==domain.size()||domain[i]=='.'){
            if(i==from||i-from>63||domain[from]=='-'||domain[i-1]=='-')invalid("Invalid domain label");from=i+1;continue;
        }
        auto c=static_cast<unsigned char>(domain[i]);if(c>127||(!std::isalnum(c)&&c!='-'))invalid("Only ASCII or punycode domains");if(std::isalpha(c))alpha=true;
    }
    if(!alpha)invalid("Use domains, not IP literals");return domain;
}
std::string private_domain_namespace(const std::string& d){
    if(d=="onion"||d.ends_with(".onion"))return "onion";
    if(d=="i2p"||d.ends_with(".i2p"))return "i2p";
    return {};
}
std::string normalize_card_domain(std::string domain){
    domain=lower(trim(std::move(domain)));if(domain==".onion"||domain=="onion"||domain=="onion.")return "onion";
    if(domain==".i2p"||domain=="i2p"||domain=="i2p.")return "i2p";
    return normalize_route_domain(std::move(domain));
}
std::vector<std::string> service_domains(const std::string& preset){
    if(preset=="ChatGPT")return {"chatgpt.com","openai.com","oaistatic.com","oaiusercontent.com"};
    if(preset=="Claude")return {"claude.ai","claude.com","anthropic.com"};
    if(preset=="Gemini")return {"gemini.google.com","aistudio.google.com","generativelanguage.googleapis.com"};
    if(preset=="Grok")return {"grok.com","x.ai"};
    if(preset=="Copilot")return {"copilot.microsoft.com","githubcopilot.com"};
    if(preset=="YouTube")return {"youtube.com","youtu.be","googlevideo.com","ytimg.com","youtube-nocookie.com","youtubei.googleapis.com","youtube.googleapis.com"};
    if(preset=="RuTube")return {"rutube.ru"};
    return {};
}
bool valid_card_rotation(unsigned seconds) noexcept {
    return seconds==0||seconds==600||seconds==900||seconds==1800||seconds==3600||seconds==7200||seconds==10800||seconds==21600;
}
bool valid_route_card_id(const std::string& id) noexcept{
    return !id.empty()&&id.size()<=80&&std::all_of(id.begin(),id.end(),[](unsigned char c){return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_';});
}
namespace {
bool card_pool(const ProcessRouteCard& c){return c.rotation_seconds||c.score_best;}
std::string pool_key(const CardPoolPlan& p){
    Json entries=Json::array();for(const auto& profile:p.profiles)entries.push_back(profile.outbound());
    return Json{{"seconds",p.rotation_seconds},{"score",p.score_best},{"profiles",entries}}.dump();
}
CardPoolPlan card_pool_plan(const ProcessRouteCard& c){
    if(!valid_card_rotation(c.rotation_seconds)||(c.rotation_seconds&&c.score_best)||!c.exit||c.exit->protocol=="direct"||c.tcp_only||!c.private_namespace.empty()||c.reserves.empty()||c.reserves.size()>16)invalid("Invalid TCP card rotation policy");
    CardPoolPlan plan{{*c.exit},c.rotation_seconds,c.score_best};
    if(!c.card_id.empty()){if(!valid_route_card_id(c.card_id))invalid("Invalid card ID");plan.card_ids.push_back(c.card_id);}
    std::set<std::string> seen{c.exit->outbound().dump()};
    for(const auto& r:c.reserves){
        if(r.protocol=="direct"||!seen.insert(r.outbound().dump()).second)invalid("Invalid or duplicate rotation server");
        plan.profiles.push_back(r);
    }
    return plan;
}
}
std::vector<CardPoolPlan> tunnel_card_pools(const TunnelOptions& o){
    std::vector<CardPoolPlan> result;std::map<std::string,std::size_t> by_key,ids;std::size_t total=0;
    for(const auto& c:o.cards)if(card_pool(c)){
        auto plan=card_pool_plan(c);auto key=pool_key(plan);auto it=by_key.find(key);
        if(it==by_key.end()){
            total+=plan.profiles.size();if(result.size()>=4||total>24)invalid("Card rotation pool limit (4 pools, 24 servers)");
            it=by_key.emplace(std::move(key),result.size()).first;result.push_back(std::move(plan));
        }
        if(!c.card_id.empty()){
            auto [id,inserted]=ids.emplace(c.card_id,it->second);
            if(!inserted&&id->second!=it->second)invalid("Card ID used for distinct pools");
            auto& members=result[it->second].card_ids;
            if(std::find(members.begin(),members.end(),c.card_id)==members.end())members.push_back(c.card_id);
        }
    }
    return result;
}
namespace {
void pool_telemetry_fields(const Json& j,std::initializer_list<const char*> keys){
    if(!j.is_object()||j.size()!=keys.size())invalid("Invalid card pool status object");
    for(auto key:keys)if(!j.contains(key))invalid("Invalid card pool status field");
}
std::uint64_t pool_uint(const Json& j,const char* key,std::uint64_t maximum){
    const auto& v=j.at(key);if(!v.is_number_unsigned())invalid("Invalid card pool status number");
    auto n=v.get<std::uint64_t>();if(n>maximum)invalid("Card pool status number limit");return n;
}
}
std::vector<CardPoolTelemetry> decode_card_pool_telemetry(const Json& j){
    if(!j.is_array()||j.size()>4)invalid("Invalid card pool status list");
    std::vector<CardPoolTelemetry> result;std::set<std::string> seen;std::size_t total=0;
    for(const auto& row:j){
        pool_telemetry_fields(row,{"cards","seconds","score","count","preferred","ratings"});
        CardPoolTelemetry item;item.rotation_seconds=static_cast<unsigned>(pool_uint(row,"seconds",21600));
        if(!row["score"].is_boolean())invalid("Invalid card score status");
        item.score_best=row["score"].get<bool>();
        if(!valid_card_rotation(item.rotation_seconds)||(item.score_best==(item.rotation_seconds!=0)))invalid("Invalid card pool status policy");
        item.count=static_cast<std::size_t>(pool_uint(row,"count",17));if(item.count<2||(total+=item.count)>24)invalid("Card pool status count limit");
        if(!row["preferred"].is_null())item.preferred=static_cast<std::size_t>(pool_uint(row,"preferred",item.count-1));
        if(!row["cards"].is_array()||row["cards"].size()>128)invalid("Invalid card status identities");
        for(const auto& id:row["cards"]){if(!id.is_string())invalid("Invalid card status ID");auto value=id.get<std::string>();if(!valid_route_card_id(value)||!seen.insert(value).second||seen.size()>128)invalid("Invalid or repeated card status ID");item.card_ids.push_back(std::move(value));}
        if(!row["ratings"].is_array()||row["ratings"].size()!=(item.score_best?item.count:0))invalid("Invalid card rating status count");
        for(const auto& rating:row["ratings"]){
            pool_telemetry_fields(rating,{"score","median_ms","successes","checks","eligible"});
            CardPoolRating r;r.score=static_cast<unsigned>(pool_uint(rating,"score",100));
            r.checks=pool_uint(rating,"checks",std::numeric_limits<std::uint64_t>::max()/100);r.successes=pool_uint(rating,"successes",r.checks);
            const auto& median=rating["median_ms"];if(!median.is_number_integer()||(median.is_number_unsigned()&&median.get<std::uint64_t>()>60000))invalid("Invalid median delay");
            r.median_ms=median.get<long long>();if(r.median_ms < -1||r.median_ms>60000||(!r.successes)!=(r.median_ms<0))invalid("Inconsistent measured delay");
            if(!rating["eligible"].is_boolean())invalid("Invalid card rating eligibility");r.eligible=rating["eligible"].get<bool>();
            if((r.eligible&&!r.successes)||(!r.checks&&r.score))invalid("Inconsistent card rating observation");
            item.ratings.push_back(r);
        }
        if(item.score_best&&item.preferred&&!item.ratings[*item.preferred].eligible)invalid("Selected card rating is not eligible");
        result.push_back(std::move(item));
    }
    return result;
}
Json encode_card_pool_telemetry(const std::vector<CardPoolTelemetry>& pools){
    Json result=Json::array();
    for(const auto& p:pools){
        Json ratings=Json::array();for(const auto& r:p.ratings)ratings.push_back({{"score",r.score},{"median_ms",r.median_ms},{"successes",r.successes},{"checks",r.checks},{"eligible",r.eligible}});
        result.push_back({{"cards",p.card_ids},{"seconds",p.rotation_seconds},{"score",p.score_best},{"count",p.count},{"preferred",p.preferred?Json(*p.preferred):Json(nullptr)},{"ratings",ratings}});
    }
    (void)decode_card_pool_telemetry(result);return result;
}
TunnelOptions tunnel_bind_card_pools(const TunnelOptions& o,const std::vector<GatewayProfile>& local,const std::vector<std::string>& paths){
    const auto groups=tunnel_card_pools(o);
    if(groups.size()!=local.size()||(groups.empty()!=paths.empty())||paths.size()>2)invalid("Unexpected card rotation binding");
    TunnelOptions bound=o;std::map<std::string,GatewayProfile> by_key;std::set<unsigned short> ports;
    for(std::size_t n=0;n<local.size();++n){
        const auto& p=local[n];if(p.protocol!="socks5"||p.host!="127.0.0.1"||p.user.empty()||p.password.size()<16||!p.port||!ports.insert(p.port).second)invalid("Rotation requires distinct authenticated loopback listeners");
        by_key.emplace(pool_key(groups[n]),p);
    }
    for(auto& c:bound.cards)if(card_pool(c)){
        c.exit=by_key.at(pool_key(card_pool_plan(c)));c.reserves.clear();c.rotation_seconds=0;c.score_best=false;c.tcp_only=true;
    }
    std::set<std::string> canonical;
    for(const auto& p:bound.internal_direct)canonical.insert(lower(normalize_process_route_path(p)));
    for(const auto& p:paths){auto path=normalize_process_route_path(p);if(canonical.insert(lower(path)).second)bound.internal_direct.push_back(path);}
    return bound;
}
std::vector<GatewayProfile> tunnel_bridge_profiles(const TunnelOptions& o){
    std::vector<GatewayProfile> profiles;std::set<std::string> seen;
    auto add=[&](const GatewayProfile& p){if(p.requires_singbox()&&seen.insert(p.outbound().dump()).second)profiles.push_back(p);};
    if(o.dns_exit.singbox_tcp_only()||(o.default_exit&&o.default_exit->singbox_tcp_only()))invalid("SOCKS4/4a supports only TCP; select it for individual cards, not the default or DNS");
    add(o.dns_exit);if(o.default_exit)add(*o.default_exit);
    for(const auto& card:o.cards){
        if(card_pool(card))continue; // handled by the separate owned stable pool
        if(card.exit){if(card.exit->singbox_tcp_only()&&!card.reserves.empty())invalid("TCP-only SOCKS4/4a cannot be combined with automatic reserves");add(*card.exit);}
        for(const auto& reserve:card.reserves){if(reserve.singbox_tcp_only())invalid("TCP-only SOCKS4/4a cannot be an automatic reserve");add(reserve);}
    }
    if(profiles.size()>32)invalid("Too many alternate core profiles (max 32)");
    return profiles;
}
TunnelOptions tunnel_bind_bridge(const TunnelOptions& o,const std::string& executable,const std::vector<GatewayProfile>& local){
    auto originals=tunnel_bridge_profiles(o);if(originals.size()!=local.size())invalid("Missing or unexpected alternate core endpoints");
    TunnelOptions bound=o;if(originals.empty())return bound;
    std::map<std::string,GatewayProfile> replacement;std::set<unsigned short> ports;
    for(std::size_t n=0;n<local.size();++n){
        const auto& p=local[n];if(p.protocol!="socks5"||p.host!="127.0.0.1"||p.user.empty()||p.password.size()<16||!ports.insert(p.port).second)invalid("Alternate core requires distinct authenticated loopback listeners");
        replacement.emplace(originals[n].outbound().dump(),p);
    }
    auto replace=[&](GatewayProfile& p){if(p.requires_singbox())p=replacement.at(p.outbound().dump());};
    replace(bound.dns_exit);if(bound.default_exit)replace(*bound.default_exit);
    for(auto& card:bound.cards){if(card_pool(card))continue;if(card.exit){if(card.exit->singbox_tcp_only())card.tcp_only=true;replace(*card.exit);}for(auto& reserve:card.reserves)replace(reserve);}
    auto normalized=normalize_process_route_path(executable);
    if(std::none_of(bound.internal_direct.begin(),bound.internal_direct.end(),[&](const auto& p){return lower(normalize_process_route_path(p))==lower(normalized);}))bound.internal_direct.push_back(normalized);
    return bound;
}
bool smart_dns_uses_bridge(const SmartDnsDomainPolicy& policy) noexcept{return policy.transport!="doh"||custom_dns_id(policy.provider_id);}
void validate_tunnel_options(const TunnelOptions& o){
    // Semantic validation only; synthetic endpoints never leave this function.
    auto pools=tunnel_card_pools(o);auto test=o;
    if(!pools.empty()){
        std::vector<GatewayProfile> local;bool alternate=false;
        for(std::size_t n=0;n<pools.size();++n){
            local.push_back(GatewayProfile::parse("socks5://validation:synthetic-validation@127.0.0.1:"+std::to_string(60900+n)));
            for(const auto& p:pools[n].profiles)alternate|=p.requires_singbox();
        }
        std::vector<std::string> paths{"C:/ContourValidation/Modules/xray/xray.exe"};
        if(alternate)paths.push_back("C:/ContourValidation/Modules/sing-box/sing-box.exe");
        test=tunnel_bind_card_pools(o,local,paths);
    }
    auto profiles=tunnel_bridge_profiles(test);
    if(!profiles.empty()){
        std::vector<GatewayProfile> local;for(std::size_t n=0;n<profiles.size();++n)local.push_back(GatewayProfile::parse("socks5://validation:synthetic-validation@127.0.0.1:"+std::to_string(61000+n)));
        test=tunnel_bind_bridge(test,"C:/ContourValidation/Modules/sing-box/sing-box.exe",local);
    }
    unsigned short validation_port=61100;std::map<std::pair<std::string,std::string>,std::pair<unsigned short,std::size_t>> secure_groups;for(auto& policy:test.smart_dns)if(smart_dns_uses_bridge(policy)){if(policy.local_dns_port)invalid("Untrusted prebound DNS policy");auto key=std::make_pair(policy.transport,policy.doh_url);if(!secure_groups.contains(key)){if(secure_groups.size()>=8)invalid("At most 8 distinct protected DNS endpoints");secure_groups[key]={validation_port++,0};}auto& group=secure_groups.at(key);group.second+=policy.domains.size();if(group.second>128)invalid("At most 128 domains per protected DNS endpoint");policy.local_dns_port=group.first;}
    if(test.system_common_dns){if(test.runtime_system_dns.empty())test.runtime_system_dns={"192.0.2.53"};if(test.runtime_egress_interface.empty())test.runtime_egress_interface="ContourValidation";}
    (void)tunnel_config(test);
}
Json tunnel_config(const TunnelOptions& o,std::vector<RouteTrafficGroup>* traffic){
    if(traffic)traffic->clear();
    if(o.interface_name.empty()||o.interface_name.size()>32||!std::all_of(o.interface_name.begin(),o.interface_name.end(),[](unsigned char c){return std::isalnum(c)||c=='-'||c=='_';})||!uuid(o.guid))invalid("Invalid tunnel identity");
    // Peer addresses (not the Windows-owned local interface addresses): packets to the
    // local /30 or /126 address can be consumed by the host stack instead of Wintun.
    auto dns4=addr4(o.gateway4),dns6=addr6(o.gateway6);
    // Do not allow plain DNS unless it is a separate explicitly configured feature.
    if(o.system_common_dns){
        if(o.runtime_system_dns.empty()||o.runtime_system_dns.size()>8||o.runtime_egress_interface.empty()||o.runtime_egress_interface.size()>256||!o.runtime_system_dns_port||std::any_of(o.runtime_egress_interface.begin(),o.runtime_egress_interface.end(),[](unsigned char c){return c<32||c==127;}))invalid("System DNS requires a verified runtime interface and configured numeric peers");
        if(!o.doh_url.empty()||!o.default_exit||o.default_exit->protocol!="direct"||!o.allow_direct_default||o.dns_exit.protocol!="direct"||!o.allow_direct_dns)invalid("System DNS only for explicit direct defaults");
    }else{
        if(!o.runtime_system_dns.empty()||!o.runtime_egress_interface.empty()||o.runtime_system_dns_port!=53)invalid("System DNS runtime binding is not applicable");
        const auto dns=Url::parse(o.doh_url);
        if(!dns.secure()||o.doh_url.find('#')!=std::string::npos||dns.path=="/")invalid("An explicit HTTPS DoH endpoint is required");
    }
    if(o.dns_exit.protocol=="direct"&&!o.allow_direct_dns)invalid("Explicit confirmation required for direct common DNS");
    if(o.cards.size()>128)invalid("Too many application routes");
    Json out=Json::array({Json{{"tag","deny"},{"protocol","freedom"},{"settings",{{"firewall",Json::array({Json{{"action","block"},{"delay","0"}}})}}}},tagged(o.dns_exit,"dns-exit"),Json{{"tag","system-dns"},{"protocol","dns"}}});
    Json rules=Json::array({Json{{"type","field"},{"inboundTag",Json::array({"dns-internal"})},{"outboundTag","dns-exit"}},Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"port",53},{"outboundTag","system-dns"}}});
    std::set<std::string> internal;
    if(o.internal_direct.size()>5)invalid("Too many internal exits");
    if(!o.internal_direct.empty()){
        out.push_back(tagged(GatewayProfile::parse("direct"),"internal-module-direct"));
        for(const auto& raw:o.internal_direct){auto path=normalize_process_route_path(raw);if(!internal.insert(lower(path)).second)invalid("Duplicate internal module");
            rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"process",Json::array({path})},{"outboundTag","internal-module-direct"}});}
    }
    Json dns_servers=Json::array(),private_dns=Json::array();Json dns_hosts=Json::object();std::set<std::string> enabled_private;
    for(const auto& c:o.cards){if(!c.private_namespace.empty()){if(c.private_namespace!="onion"&&c.private_namespace!="i2p")invalid("Unknown private network");enabled_private.insert(c.private_namespace);}}
    for(const auto& ns:{"onion","i2p"}){auto key=std::string("domain:")+ns;if(enabled_private.contains(ns))private_dns.push_back(key);else dns_hosts[key]=Json::array({"0.0.0.0","::"});}
    if(!private_dns.empty())dns_servers.push_back(Json{{"address","fakedns"},{"domains",private_dns},{"skipFallback",true},{"tag","dns-private"}});
    std::vector<std::string> dns_claims;std::size_t dns_index=0;
    if(o.smart_dns.size()>32)invalid("Too many Smart DNS policies");
    for(const auto& policy:o.smart_dns){
        if(policy.provider_id.empty()||policy.domains.empty()||policy.domains.size()>64)invalid("Invalid Smart DNS policy");
        const bool protected_transport=smart_dns_uses_bridge(policy);
        if(protected_transport){if(policy.transport!="doh"&&policy.transport!="dot"&&policy.transport!="doq")invalid("Invalid protected DNS transport");const auto endpoint=custom_dns_id(policy.provider_id)?parse_custom_dns_endpoint(policy.doh_url,policy.transport,false):parse_secure_dns_endpoint(policy.doh_url,policy.transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq,false);if(endpoint.port==53)invalid("Protected DNS port 53 conflicts with system DNS capture");if(!policy.local_dns_port)invalid("Protected DNS requires owned bridge");}
        else {const auto url=Url::parse(policy.doh_url);if(policy.transport!="doh"||policy.local_dns_port||!url.secure()||url.path=="/"||policy.doh_url.find('#')!=std::string::npos)invalid("Invalid DoH policy");}
        Json match=Json::array();for(const auto& raw:policy.domains){auto d=normalize_route_domain(raw);if(!private_domain_namespace(d).empty())invalid("Private network cannot use ordinary Smart DNS");
            for(const auto& previous:dns_claims)if(d==previous||d.ends_with("."+previous)||previous.ends_with("."+d))invalid("Conflicting shared DNS domain policies");
            dns_claims.push_back(d);match.push_back("domain:"+d);
        }
        auto tag="dns-smart-"+std::to_string(++dns_index);auto exit=tag+"-direct";
        dns_servers.push_back(Json{{"address",protected_transport?"tcp+local://127.0.0.1:"+std::to_string(policy.local_dns_port):policy.doh_url},{"domains",match},{"skipFallback",true},{"tag",tag}});
        if(!protected_transport){out.push_back(tagged(GatewayProfile::parse("direct"),exit));rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({tag})},{"outboundTag",exit}});}
    }
    // Only the exact OS-configured numeric peers captured before TUN mutation.
    // Explicit tags use the existing direct DNS exit; selected domains retain skipFallback.
    if(o.system_common_dns){
        std::set<std::string> seen;unsigned index=0;
        for(const auto& peer:o.runtime_system_dns){
            std::string text;
            if(peer.find(':')!=std::string::npos){if(peer.find('%')!=std::string::npos)invalid("Scoped IPv6 system DNS unsupported");const auto ip=Subnet6::parse(peer+"/128");text="["+Subnet6::text(ip.address)+"]";}
            else{text=Subnet4::text(Subnet4::ip(peer));}
            if(!seen.insert(text).second)invalid("Duplicate system DNS peer");
            const auto tag="dns-ordinary-"+std::to_string(++index);dns_servers.push_back(Json{{"address","udp://"+text+":"+std::to_string(o.runtime_system_dns_port)},{"tag",tag}});
            rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({tag})},{"outboundTag","dns-exit"}});
        }
    }else dns_servers.push_back(o.doh_url);
    std::map<std::string,std::vector<std::string>> claims;
    Json balancers=Json::array();std::map<std::string,std::string> reserve_groups;std::map<std::string,std::vector<std::string>> reserve_traffic;std::size_t observed_count=0;
    struct Ranked {int priority;Json rule;};std::vector<Ranked> ordered,private_ordered;std::size_t index=0;
    for(const auto& card:o.cards){
        if(card_pool(card))invalid("Card rotation requires authenticated runtime binding");
        auto path=card.executable.empty()?std::string{}:normalize_process_route_path(card.executable);
        std::vector<std::string> domains,normal_domains,special_domains;for(const auto& d:card.domains){auto value=normalize_card_domain(d);domains.push_back(value);auto ns=private_domain_namespace(value);
            if(ns.empty()){if(card.private_namespace=="i2p")invalid("I2P has no clearnet outproxy");normal_domains.push_back(value);}
            else{if(card.exit&&card.private_namespace!=ns)invalid("Private names require matching Tor/I2P route");special_domains.push_back(value);}}
        if(!card.private_namespace.empty()&&(!card.exit||!card.tcp_only||card.exit->protocol!="socks5"||card.exit->host!="127.0.0.1"||!card.reserves.empty()))invalid("Private route requires verified TCP-only local SOCKS");
        if(path.empty()&&domains.empty())invalid("Application or domain required");
        if(domains.size()>64)invalid("Too many domains in card");
        const auto scope=lower(path);if(internal.contains(scope))invalid("Bundled module cannot be a user routing card");auto& claimed=claims[scope];
        auto overlaps=[](const std::string& a,const std::string& b){return a==b||a.ends_with("."+b)||b.ends_with("."+a);};
        if(domains.empty()){
            if(std::find(claimed.begin(),claimed.end(),"")!=claimed.end())invalid("Duplicate application route");claimed.push_back("");
        }else for(const auto& d:domains){
            for(const auto& known:claimed)if(!known.empty()&&overlaps(d,known))invalid("Overlapping domain rules in the same application scope");
            claimed.push_back(d);
        }
        std::string chosen="deny",balancer;
        if(!card.reserves.empty()){
            if(!card.exit||card.exit->protocol=="direct"||card.tcp_only||card.reserves.size()>16)invalid("Server reserves require a normal selected server");
            Json group=Json::array({card.exit->outbound()});std::set<std::string> unique{card.exit->outbound().dump()};
            for(const auto& reserve:card.reserves){
                if(reserve.protocol=="direct"||!unique.insert(reserve.outbound().dump()).second)invalid("Invalid or duplicate reserve server");
                group.push_back(reserve.outbound());
            }
            auto key=group.dump();auto found=reserve_groups.find(key);
            if(found!=reserve_groups.end())balancer=found->second;
            else{
                observed_count+=group.size();if(observed_count>24)invalid("Too many automatically monitored servers (max 24)");
                auto id=std::to_string(++index),primary="observed-app-"+id+"-primary",reserve_prefix="observed-app-"+id+"-reserve-",reserve_balancer="reserve-"+id,loop="reserve-loop-"+id,loop_in="reserve-in-"+id;
                balancer="primary-"+id;reserve_groups.emplace(std::move(key),balancer);
                out.push_back(tagged(*card.exit,primary));reserve_traffic[balancer].push_back(primary);
                std::size_t r=0;for(const auto& reserve:card.reserves){auto tag=reserve_prefix+std::to_string(++r);out.push_back(tagged(reserve,tag));reserve_traffic[balancer].push_back(std::move(tag));}
                // Keep the primary while its HTTPS connection probe responds; select the
                // lowest-latency observed reserve only when primary is unavailable.
                balancers.push_back(Json{{"tag",balancer},{"selector",Json::array({primary})},{"strategy",{{"type","leastPing"}}},{"fallbackTag",loop}});
                balancers.push_back(Json{{"tag",reserve_balancer},{"selector",Json::array({reserve_prefix})},{"strategy",{{"type","leastPing"}}},{"fallbackTag","deny"}});
                out.push_back(Json{{"tag",loop},{"protocol","loopback"},{"settings",{{"inboundTag",loop_in}}}});
                rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({loop_in})},{"balancerTag",reserve_balancer}});
            }
        }else if(card.exit){chosen="app-"+std::to_string(++index);out.push_back(tagged(*card.exit,chosen));}
        if(traffic&&card.exit&&!card.card_id.empty()){
            if(!valid_route_card_id(card.card_id))invalid("Invalid traffic card identity");
            traffic->push_back({{card.card_id},balancer.empty()?std::vector<std::string>{chosen}:reserve_traffic.at(balancer)});
        }
        const int priority=domains.empty()?2:path.empty()?1:0;
        auto emit_rule=[&](const std::vector<std::string>& selected,std::vector<Ranked>& into,bool force_deny=false){
            Json rule={{"type","field"},{"inboundTag",Json::array({"tun"})}};
            if(force_deny)rule["outboundTag"]="deny";else if(balancer.empty())rule["outboundTag"]=chosen;else rule["balancerTag"]=balancer;
            if(!path.empty())rule["process"]=Json::array({path});
            if(!selected.empty()){Json values=Json::array();for(const auto& d:selected)values.push_back("domain:"+d);rule["domain"]=values;}
            if(card.tcp_only&&!force_deny){if(!card.exit||card.exit->protocol!="socks5"||card.exit->host!="127.0.0.1")invalid("TCP-only flag requires an owned local SOCKS exit");
                auto deny=rule;deny["network"]="udp";deny["outboundTag"]="deny";into.push_back({priority,std::move(deny)});rule["network"]="tcp";}
            into.push_back({priority,std::move(rule)});
        };
        if(!card.private_namespace.empty()&&domains.empty())special_domains.push_back(card.private_namespace);
        if(!special_domains.empty())emit_rule(special_domains,private_ordered);
        if(!normal_domains.empty()||domains.empty())emit_rule(normal_domains,ordered,card.private_namespace=="i2p");
    }
    auto by_priority=[](const auto& x,const auto& y){return x.priority<y.priority;};
    std::stable_sort(private_ordered.begin(),private_ordered.end(),by_priority);
    for(auto& item:private_ordered)rules.push_back(std::move(item.rule));
    // Unmatched private names and stale synthetic addresses must never reach a
    // generic direct route, common DNS or an unrelated selected proxy.
    rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"domain",Json::array({"domain:onion","domain:i2p"})},{"outboundTag","deny"}});
    rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"ip",Json::array({"198.19.0.0/16","fd89:434f:4e54:dead::/112"})},{"outboundTag","deny"}});
    std::stable_sort(ordered.begin(),ordered.end(),by_priority);
    for(auto& item:ordered)rules.push_back(std::move(item.rule));
    std::string fallback="deny";if(o.default_exit){if(o.default_exit->protocol=="direct"&&!o.allow_direct_default)invalid("Explicit confirmation required for direct default route");fallback="default-exit";out.push_back(tagged(*o.default_exit,fallback));}
    rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"tun"})},{"outboundTag",fallback}});
    Json settings={{"name",o.interface_name},{"desc","Contour Scope Pro"},{"guid",o.guid},{"mtu",1500},{"gateway",Json::array({o.gateway4,o.gateway6})},{"dns",Json::array({dns4,dns6})},{"autoSystemRoutingTable",Json::array({"0.0.0.0/0","::/0"})},{"autoOutboundsInterface",o.system_common_dns?o.runtime_egress_interface:"auto"},{"autoSystemWfpBlockLeak",Json::array({"all","dns","misconfigtun"})}};
    Json config={{"log",{{"loglevel","none"}}},{"dns",{{"tag","dns-internal"},{"hosts",dns_hosts},{"servers",dns_servers},{"disableFallbackIfMatch",true},{"enableParallelQuery",false}}},{"inbounds",Json::array({Json{{"tag","tun"},{"protocol","tun"},{"settings",settings},{"sniffing",{{"enabled",true},{"destOverride",Json::array({"http","tls","quic"})},{"routeOnly",true}}}}})},{"outbounds",out},{"routing",{{"domainStrategy","AsIs"},{"rules",rules}}}};
    if(!private_dns.empty()){
        config["fakedns"]=Json::array({Json{{"ipPool","198.19.0.0/16"},{"poolSize",4096}},Json{{"ipPool","fd89:434f:4e54:dead::/112"},{"poolSize",4096}}});
        config["inbounds"][0]["sniffing"]["destOverride"].push_back("fakedns");
    }
    if(!balancers.empty()){
        config["routing"]["balancers"]=balancers;
        // The pinned Xray observatory measures HTTPS transport availability/RTT, not
        // application content or HTTP 204 correctness. No direct fallback is introduced.
        config["observatory"]={{"subjectSelector",Json::array({"observed-app-"})},{"probeURL","https://www.gstatic.com/generate_204"},{"probeInterval","30s"},{"enableConcurrency",true}};
    }
    if(traffic)merge_route_traffic_groups(*traffic);
    return config;
}

namespace {
template<class T> void sort_unique(std::vector<T>& v){std::sort(v.begin(),v.end());v.erase(std::unique(v.begin(),v.end()),v.end());}
bool intersects(const std::vector<std::string>& a,const std::vector<std::string>& b){return std::any_of(a.begin(),a.end(),[&](const auto& x){return std::find(b.begin(),b.end(),x)!=b.end();});}
bool checked_add(std::uint64_t& total,std::uint64_t v){if(v>std::numeric_limits<std::uint64_t>::max()-total)return false;total+=v;return true;}
std::optional<std::uint64_t> traffic_number(const Json& j){if(j.is_null())return {};if(!j.is_number_unsigned())invalid("Invalid route traffic count");return j.get<std::uint64_t>();}
Json traffic_value(const std::optional<std::uint64_t>& v){return v?Json(*v):Json(nullptr);}
}
void merge_route_traffic_groups(std::vector<RouteTrafficGroup>& groups,const std::vector<std::string>& shared_cards){
    for(auto& g:groups){sort_unique(g.card_ids);sort_unique(g.tags);}
    for(std::size_t i=0;i<groups.size();++i)for(std::size_t j=i+1;j<groups.size();){
        auto& a=groups[i];const auto& b=groups[j];
        const bool shared_binding=!shared_cards.empty()&&intersects(a.card_ids,shared_cards)&&intersects(b.card_ids,shared_cards);
        if(intersects(a.card_ids,b.card_ids)||intersects(a.tags,b.tags)||shared_binding){
            a.card_ids.insert(a.card_ids.end(),b.card_ids.begin(),b.card_ids.end());a.tags.insert(a.tags.end(),b.tags.begin(),b.tags.end());sort_unique(a.card_ids);sort_unique(a.tags);
            groups.erase(groups.begin()+j);j=i+1; // repeat after transitive union
        }else ++j;
    }
    std::sort(groups.begin(),groups.end(),[](const auto& a,const auto& b){return a.card_ids<b.card_ids;});
}
void add_private_route_metrics(Json& config,unsigned short port,const std::string& password){
    if(!port||password.size()!=48||!std::all_of(password.begin(),password.end(),[](unsigned char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');})||config.contains("metrics")||config.contains("api"))invalid("Invalid private metrics binding");
    constexpr auto inlet="contour-private-metrics-in",outlet="contour-private-metrics-out";
    for(const auto& row:config.at("inbounds"))if(row.value("tag","")==inlet)invalid("Duplicate metrics inlet");
    for(const auto& row:config.at("outbounds"))if(row.value("tag","")==outlet)invalid("Duplicate metrics outlet");
    config["stats"]=Json::object();config["policy"]["system"]={{"statsOutboundUplink",true},{"statsOutboundDownlink",true}};
    config["metrics"]={{"tag",outlet}}; // no metrics.listen; only the internal Xray handler
    config["inbounds"].push_back(Json{{"tag",inlet},{"listen","127.0.0.1"},{"port",port},{"protocol","socks"},{"settings",{{"auth","password"},{"accounts",Json::array({Json{{"user","contour-metrics"},{"pass",password}}})},{"udp",false}}}});
    auto& rules=config["routing"]["rules"];
    rules.insert(rules.begin(),Json{{"type","field"},{"inboundTag",Json::array({inlet})},{"outboundTag","deny"}});
    rules.insert(rules.begin(),Json{{"type","field"},{"inboundTag",Json::array({inlet})},{"network","tcp"},{"ip",Json::array({"127.0.0.1"})},{"port",1},{"outboundTag",outlet}});
}
std::vector<RouteTrafficRow> decode_route_traffic(const Json& j){
    if(!j.is_array()||j.size()>128)invalid("Invalid route traffic rows");std::vector<RouteTrafficRow> rows;std::set<std::string> ids;
    for(const auto& item:j){pool_telemetry_fields(item,{"cards","up","down","up_rate","down_rate"});RouteTrafficRow row;
        if(!item["cards"].is_array()||item["cards"].empty()||item["cards"].size()>128)invalid("Invalid traffic cards");
        for(const auto& card:item["cards"]){if(!card.is_string())invalid("Invalid traffic card");auto id=card.get<std::string>();if(!valid_route_card_id(id)||!ids.insert(id).second)invalid("Duplicate or invalid traffic card");row.card_ids.push_back(std::move(id));}
        row.uplink=traffic_number(item["up"]);row.downlink=traffic_number(item["down"]);row.up_per_sec=traffic_number(item["up_rate"]);row.down_per_sec=traffic_number(item["down_rate"]);
        if(bool(row.uplink)!=bool(row.downlink)||bool(row.up_per_sec)!=bool(row.down_per_sec)||(row.up_per_sec&&!row.uplink))invalid("Incomplete traffic receipt");rows.push_back(std::move(row));
    }return rows;
}
Json encode_route_traffic(const std::vector<RouteTrafficRow>& rows){Json result=Json::array();for(const auto& row:rows)result.push_back(Json{{"cards",row.card_ids},{"up",traffic_value(row.uplink)},{"down",traffic_value(row.downlink)},{"up_rate",traffic_value(row.up_per_sec)},{"down_rate",traffic_value(row.down_per_sec)}});(void)decode_route_traffic(result);return result;}
RouteTrafficAccumulator::RouteTrafficAccumulator(std::vector<RouteTrafficGroup> groups):groups_(std::move(groups)),previous_(groups_.size()){}
std::vector<RouteTrafficRow> RouteTrafficAccumulator::observe(const std::string& raw,std::uint64_t tick){
    Json doc;bool valid=false;
    try{
        if(raw.empty()||raw.size()>128*1024)throw std::runtime_error("Unusable metrics");
        std::vector<std::set<std::string>> objects;bool duplicate=false;
        doc=Json::parse(raw,[&](int,Json::parse_event_t event,Json& parsed){if(event==Json::parse_event_t::object_start)objects.emplace_back();else if(event==Json::parse_event_t::object_end){if(!objects.empty())objects.pop_back();}else if(event==Json::parse_event_t::key){if(objects.empty()||!objects.back().insert(parsed.get<std::string>()).second)duplicate=true;}return true;});
        valid=!duplicate&&doc.contains("stats")&&doc["stats"].is_object()&&doc["stats"].contains("outbound")&&doc["stats"]["outbound"].is_object();
    }catch(...){}
    std::vector<RouteTrafficRow> rows;
    for(std::size_t i=0;i<groups_.size();++i){const auto& g=groups_[i];auto& last=previous_[i];RouteTrafficRow row;row.card_ids=g.card_ids;
        std::uint64_t up=0,down=0;std::vector<std::pair<std::uint64_t,std::uint64_t>> values;bool complete=valid&&!g.tags.empty();
        if(complete)try{const auto& counts=doc["stats"]["outbound"];for(const auto& tag:g.tags){const auto& one=counts.at(tag);auto u=traffic_number(one.at("uplink")),d=traffic_number(one.at("downlink"));if(!u||!d||!checked_add(up,*u)||!checked_add(down,*d)){complete=false;break;}values.emplace_back(*u,*d);}}catch(...){complete=false;}
        if(complete){row.uplink=up;row.downlink=down;const auto elapsed=tick>last.tick?tick-last.tick:0;bool delta=last.tick&&elapsed>=500&&elapsed<=6000&&last.raw.size()==values.size();std::uint64_t du=0,dd=0;
            if(delta)for(std::size_t n=0;n<values.size();++n){auto [u,d]=values[n];auto [pu,pd]=last.raw[n];if(u<pu||d<pd||!checked_add(du,u-pu)||!checked_add(dd,d-pd)){delta=false;break;}}
            if(delta&&du<=std::numeric_limits<std::uint64_t>::max()/1000&&dd<=std::numeric_limits<std::uint64_t>::max()/1000){row.up_per_sec=du*1000/elapsed;row.down_per_sec=dd*1000/elapsed;}
            last={std::move(values),tick};
        }else last={};
        rows.push_back(std::move(row));
    }return rows;
}

}
