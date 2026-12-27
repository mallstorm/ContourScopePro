#include "contour/lan_plan.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
std::uint32_t canonical_ip(const std::string& ip){auto n=Subnet4::ip(ip);if(Subnet4::text(n)!=ip)throw std::invalid_argument("Некорректный IPv4");return n;}
unsigned port(const std::string& raw){auto s=trim(raw);unsigned n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||s.size()>5||r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||n==0||n>65535)throw std::invalid_argument("Порт должен быть 1–65535");return n;}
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
}
