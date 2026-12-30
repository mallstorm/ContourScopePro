#include "contour/lan_plan.hpp"
#include "contour/ip_lookup.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>
namespace contour {
std::string lan_scope_receipt_key(const LanScope& s){if(s.guid.empty()||!s.interface_index||s.source.empty()||s.prefix<1||s.prefix>32)return {};return s.guid+"|"+std::to_string(s.interface_index)+"|"+s.source+"/"+std::to_string(s.prefix);}
std::string network_receipt_material(std::string_view digest,std::string_view session,std::uint64_t epoch,std::uint64_t generation){
    if(digest.size()!=64||session.empty()||!std::all_of(digest.begin(),digest.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))return {};
    return std::string(session)+"|"+std::to_string(epoch)+"|"+std::to_string(generation)+"|"+std::string(digest);
}
bool current_network_receipt(std::string_view completed,std::string_view current,bool complete,bool observed_change){return complete&&!observed_change&&completed.size()==64&&current.size()==64&&completed==current&&std::all_of(completed.begin(),completed.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
bool lan_observed_drift_requires_stop(bool known,bool same,bool exact,bool epoch) noexcept{return epoch||!exact||(known&&!same);}
bool current_lan_receipt(const LanScopeReceipt& a,const LanScopeReceipt& b,bool complete,bool changed){return !a.key.empty()&&a.key==b.key&&current_network_receipt(a.digest,b.digest,complete,changed);}

namespace {
std::uint32_t canonical_ip(const std::string& ip){auto n=Subnet4::ip(ip);if(Subnet4::text(n)!=ip)throw std::invalid_argument("Некорректный IPv4");return n;}
unsigned port(const std::string& raw){auto s=trim(raw);unsigned n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||s.size()>5||r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||n==0||n>65535)throw std::invalid_argument("Порт должен быть 1–65535");return n;}
}
void prioritize_lan_scopes(std::vector<LanScope>& scopes){
    auto rank=[](const LanScope& s){const bool has_default=s.default_metric!=UINT64_MAX;return s.hardware&&s.egress?0:s.hardware&&has_default?1:s.egress?2:has_default?3:s.hardware&&s.gateway?4:s.gateway?5:s.hardware?6:7;};
    std::stable_sort(scopes.begin(),scopes.end(),[&](const LanScope& a,const LanScope& b){const auto ra=rank(a),rb=rank(b);if(ra!=rb)return ra<rb;if(a.default_metric!=b.default_metric)return a.default_metric<b.default_metric;if(a.interface_index!=b.interface_index)return a.interface_index<b.interface_index;return a.source<b.source;});
}
bool private_lan_ipv4(std::uint32_t n){
    return (n>>24)==10||(n>>20)==0xac1||(n>>16)==0xc0a8||(n>>16)==0xa9fe;
}
Subnet4 lan_scan_subnet(const LanScope& scope){
    auto source=canonical_ip(scope.source);
    if(!private_lan_ipv4(source)||scope.interface_index==0||scope.prefix<1||scope.prefix>30)throw std::invalid_argument("Только локальный IPv4-интерфейс в частной подсети");
    Subnet4 network{source,std::max(24,scope.prefix)};
    if(source==network.network()||source==network.broadcast())throw std::invalid_argument("Недопустимый адрес интерфейса");
    return network;
}
std::vector<std::string> lan_scan_targets(const LanScope& scope){
    auto net=lan_scan_subnet(scope);std::vector<std::string> out;for(auto ip=net.network()+1;ip<net.broadcast();++ip)if(ip!=net.address)out.push_back(Subnet4::text(ip));
    if(out.empty()||out.size()>254)throw std::invalid_argument("Недопустимый диапазон LAN");return out;
}
bool lan_scope_contains(const LanScope& scope,const std::string& ipv4){
    try{auto net=lan_scan_subnet(scope);auto n=canonical_ip(ipv4);return net.contains(n)&&n!=net.network()&&n!=net.broadcast()&&n!=net.address;}catch(...){return false;}
}
std::optional<std::string> lan_gateway_address(const LanScope& scope,const std::vector<LanGatewayRoute>& routes){
    try{
        const auto key=lan_scope_receipt_key(scope);if(!scope.hardware||key.empty()||scope.prefix<1||scope.prefix>30)return {};
        const auto own=canonical_ip(scope.source);if(!private_lan_ipv4(own))return {};
        Subnet4 actual{own,scope.prefix};if(own==actual.network()||own==actual.broadcast())return {};
        std::uint64_t best=UINT64_MAX;std::set<std::string> hops;
        for(const auto& route:routes)if(route.key==key){if(route.metric<best){best=route.metric;hops.clear();}if(route.metric==best)hops.insert(route.address);}
        if(best==UINT64_MAX||hops.size()!=1)return {};
        const auto ip=canonical_ip(*hops.begin());if(!private_lan_ipv4(ip)||!actual.contains(ip)||ip==own||ip==actual.network()||ip==actual.broadcast())return {};
        return *hops.begin();
    }catch(...){return {};}
}
bool lan_guided_target(const LanScope& scope,std::string_view target) noexcept{
    try{return scope.hardware&&!lan_scope_receipt_key(scope).empty()&&lan_scope_contains(scope,std::string(target));}catch(...){return false;}
}
std::vector<unsigned short> parse_port_list(const std::string& input){
    if(input.empty()||input.size()>512)throw std::invalid_argument("Укажите список портов или диапазон (до 64)");
    std::set<unsigned short> values;std::size_t start=0;
    while(start<input.size()){
        auto end=input.find(',',start);if(end==std::string::npos)end=input.size();auto raw=trim(input.substr(start,end-start));
        auto dash=raw.find('-');auto first=port(raw.substr(0,dash)),last=dash==std::string::npos?first:port(raw.substr(dash+1));
        if(first>last||last-first>=64)throw std::invalid_argument("Диапазон ограничен 64 портами");
        for(auto n=first;n<=last;++n){values.insert(static_cast<unsigned short>(n));if(values.size()>64)throw std::invalid_argument("Не более 64 уникальных портов");}
        if(end==input.size())break;
        start=end+1;if(start==input.size())throw std::invalid_argument("Пустой номер порта");
    }
    return {values.begin(),values.end()};
}
ExposureTarget parse_exposure_target(const std::string& input){
    auto host=trim(input);if(host.size()>253||host.empty())throw std::invalid_argument("Укажите один адрес или имя узла");
    if(host=="127.0.0.1"||host=="::1")return {host,true,true};
    // A string containing a colon is a literal, not a URL or port suffix.
    bool numeric=host.find(':')!=std::string::npos||std::all_of(host.begin(),host.end(),[](unsigned char c){return (c>='0'&&c<='9')||c=='.';});
    if(numeric){auto ip=parse_lookup_target(host);if(ip.kind==LookupKind::asn||!ip.public_scope)throw std::invalid_argument("Укажите публичный IP или localhost для локального контроля");return {ip.canonical,true,false};}
    if(host.back()=='.')host.pop_back();
    if(host.empty()||host.find('.')==std::string::npos)throw std::invalid_argument("Требуется полное DNS-имя, не локальное имя");
    for(auto& c:host){if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');}
    for(std::size_t at=0;at<host.size();){auto end=host.find('.',at);if(end==std::string::npos)end=host.size();auto n=end-at;
        if(n==0||n>63||host[at]=='-'||host[end-1]=='-')throw std::invalid_argument("Некорректное DNS-имя");
        for(auto i=at;i<end;++i){auto c=host[i];if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'))throw std::invalid_argument("Только DNS-имя без URL, порта и маски");}
        if(end==host.size()){if(std::all_of(host.begin()+at,host.end(),[](char c){return c>='0'&&c<='9';}))throw std::invalid_argument("Некорректное DNS-имя");break;}at=end+1;
        if(at==host.size())throw std::invalid_argument("Пустая метка DNS");
    }
    return {host,false,false};
}
std::vector<std::string> exposure_addresses(const ExposureTarget& raw,const std::vector<std::string>& resolved,std::size_t port_count){
    auto target=parse_exposure_target(raw.host);
    if(target.literal!=raw.literal||target.local_control!=raw.local_control||port_count==0||port_count>64)throw std::invalid_argument("Некорректное задание");
    if(target.literal){if(!resolved.empty())throw std::invalid_argument("IP не требует DNS");return {target.host};}
    if(resolved.empty()||resolved.size()>64)throw std::invalid_argument("DNS не вернул допустимый список адресов");
    std::set<std::string> unique;
    for(const auto& raw_ip:resolved){auto ip=parse_lookup_target(raw_ip);if(ip.kind==LookupKind::asn||!ip.public_scope)throw std::invalid_argument("DNS вернул непубличный адрес: проверка остановлена");unique.insert(ip.canonical);}
    if(unique.size()>4||unique.size()*port_count>64)throw std::invalid_argument("Слишком много адресов/портов. Выберите конкретный публичный IP.");
    return {unique.begin(),unique.end()};
}
}
