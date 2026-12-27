#include "contour/ip_lookup.hpp"
#include "contour/subscription.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void bad(const char* what){throw std::invalid_argument(what);}
std::uint32_t u32(const std::string& s){
    std::uint32_t value=0;if(s.empty()||s.size()>10||(s.size()>1&&s[0]=='0'))bad("Некорректный ASN");
    auto r=std::from_chars(s.data(),s.data()+s.size(),value);if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())bad("Некорректный ASN");return value;
}
std::uint32_t json_u32(const Json& j){
    if(j.is_number_unsigned()){auto n=j.get<std::uint64_t>();if(n<=std::numeric_limits<std::uint32_t>::max())return static_cast<std::uint32_t>(n);}
    if(j.is_number_integer()){auto n=j.get<std::int64_t>();if(n>=0&&n<=std::numeric_limits<std::uint32_t>::max())return static_cast<std::uint32_t>(n);}
    if(j.is_string())return u32(j.get<std::string>());bad("Некорректное числовое поле RDAP");
}
bool public_asn(std::uint32_t n){return n>0&&n!=23456&&!(n>=64496&&n<=65535)&&!(n>=65536&&n<=65551)&&n<4200000000u;}
std::pair<std::uint32_t,std::uint32_t> as_range(const std::string& s){
    const auto i=s.find('-');auto first=u32(s.substr(0,i)),last=i==std::string::npos?first:u32(s.substr(i+1));if(first>last)bad("Некорректный диапазон ASN");return {first,last};
}
std::uint32_t strict_v4(const std::string& raw){
    auto ip=Subnet4::ip(raw);if(Subnet4::text(ip)!=raw)bad("Требуется канонический IPv4-адрес");return ip;
}
Subnet6 strict_v6(const std::string& raw){
    if(raw.find(':')==std::string::npos||raw.find_first_of("/%[]")!=std::string::npos||trim(raw)!=raw)bad("Требуется IPv6 без зоны и префикса");
    return Subnet6::parse(raw+"/128");
}
bool contains6(const Subnet6& prefix,const std::array<unsigned char,16>& address){
    return address>=prefix.network&&address<=prefix.last;
}
bool authority(const Url& url){
    return url.secure()&&url.port==443&&
       ((url.host=="rdap.afrinic.net"&&url.path=="/rdap/")||
        (url.host=="rdap.apnic.net"&&url.path=="/")||
        (url.host=="rdap.arin.net"&&url.path=="/registry/")||
        (url.host=="rdap.db.ripe.net"&&url.path=="/")||
        (url.host=="rdap.lacnic.net"&&url.path=="/rdap/"));
}
std::string clean(const Json& j,const char* key,std::size_t cap=256){
    auto it=j.find(key);if(it==j.end()||!it->is_string())return {};
    auto s=it->get<std::string>();if(s.size()>cap)return {};
    for(unsigned char c:s)if(c<32||c==127)return {};return trim(std::move(s));
}
void field(std::vector<Fact>& facts,const std::string& name,const std::string& value){
    if(!value.empty())facts.push_back({name,"observed",value,0});
}
}
LookupTarget parse_lookup_target(std::string value){
    value=trim(std::move(value));if(value.empty()||value.size()>64)bad("Укажите IP-адрес или ASN, например AS12345");
    if(value.starts_with("AS")||value.starts_with("as")||value.starts_with("As")||value.starts_with("aS")){
        auto n=u32(value.substr(2));return {LookupKind::asn,"AS"+std::to_string(n),n,public_asn(n)};
    }
    if(value.find(':')!=std::string::npos){auto n=strict_v6(value);auto s=Subnet6::text(n.address);return {LookupKind::ipv6,s,0,public_source_ipv6(s)};}
    if(value.find('.')==std::string::npos)bad("Для автономной системы используйте префикс AS");
    auto n=strict_v4(value);auto s=Subnet4::text(n);return {LookupKind::ipv4,s,0,public_source_ipv4(s)};
}
std::string rdap_bootstrap_url(LookupKind kind){
    return kind==LookupKind::ipv4?"https://data.iana.org/rdap/ipv4.json":kind==LookupKind::ipv6?"https://data.iana.org/rdap/ipv6.json":"https://data.iana.org/rdap/asn.json";
}
Url rdap_query_url(const Json& bootstrap,const LookupTarget& target){
    if(!target.public_scope)bad("Локальные и специальные адреса не требуют публичного RDAP");
    if(!bootstrap.is_object()||bootstrap.value("version","")!="1.0")bad("Неизвестная версия IANA RDAP");
    const auto& services=bootstrap.at("services");if(!services.is_array()||services.empty()||services.size()>512)bad("Некорректный список IANA");
    std::optional<Url> best;std::uint64_t best_score=0;bool matched=false;std::size_t entries=0;
    for(const auto& service:services){
        if(!service.is_array()||service.size()!=2||!service[0].is_array()||!service[1].is_array()||service[1].size()>16)bad("Некорректная запись IANA");
        std::optional<std::uint64_t> score;
        for(const auto& entry:service[0]){
            if(++entries>4096||!entry.is_string())bad("Лимит диапазонов IANA");
            auto raw=entry.get<std::string>();if(raw.size()>80)bad("Некорректный диапазон IANA");
            std::optional<std::uint64_t> candidate;
            if(target.kind==LookupKind::asn){
                auto [first,last]=as_range(raw);if(first<=target.asn&&target.asn<=last)candidate=0x100000000ull-(static_cast<std::uint64_t>(last)-first);
            }else if(target.kind==LookupKind::ipv4){
                if(raw.find('/')==std::string::npos)bad("IANA требует CIDR");auto prefix=Subnet4::parse(raw);if(prefix.contains(strict_v4(target.canonical)))candidate=static_cast<unsigned>(prefix.prefix);
            }else{
                if(raw.find('/')==std::string::npos)bad("IANA требует CIDR");auto prefix=Subnet6::parse(raw);if(contains6(prefix,strict_v6(target.canonical).address))candidate=static_cast<unsigned>(prefix.prefix);
            }
            if(candidate&&(!score||*candidate>*score))score=candidate;
        }
        if(!score|| (matched&&*score<best_score))continue;
        std::optional<Url> selected;
        for(const auto& value:service[1]){
            if(!value.is_string())bad("Некорректный сервер IANA");
            auto raw=value.get<std::string>();if(raw.find_first_of("?#@")!=std::string::npos)continue;
            try{auto u=Url::parse(raw);if(authority(u)){selected=u;break;}}catch(...){}
        }
        // Never silently choose a broader allocation if the most-specific registry is unsupported.
        if(!matched||*score>best_score){matched=true;best_score=*score;best=selected;}
        else if(selected&&best&&selected->origin()+selected->path!=best->origin()+best->path)bad("Неоднозначный реестр IANA");
        else if(selected&&!best)best=selected;
    }
    if(!best)bad("IANA не определила поддерживаемый HTTPS-сервер регистрации");
    best->path+=(target.kind==LookupKind::asn?"autnum/"+std::to_string(target.asn):"ip/"+target.canonical);return *best;
}

Url rdap_redirect_url(const Url& current,const std::string& location,const LookupTarget& target){
    if(location.empty()||location.size()>2048||location.find_first_of("?#@")!=std::string::npos||location.starts_with("//"))bad("Неподдерживаемое перенаправление RDAP");
    auto next=Url::parse(location.starts_with("/")?current.origin()+location:location);
    const auto marker=target.kind==LookupKind::asn?"/autnum/":"/ip/";
    const auto at=next.path.find(marker);if(at==std::string::npos)bad("RDAP перенаправляет вне запроса");
    auto base=next;base.path=next.path.substr(0,at+1);
    if(!authority(base))bad("RDAP перенаправление вне официальных региональных реестров");
    auto suffix=next.path.substr(at+std::string(marker).size());auto parsed=parse_lookup_target(target.kind==LookupKind::asn?"AS"+suffix:suffix);
    if(parsed.kind!=target.kind||parsed.canonical!=target.canonical)bad("RDAP перенаправление меняет цель");
    return next;
}
std::vector<Fact> rdap_registration(const Json& response,const LookupTarget& target){
    if(!response.is_object())bad("Некорректный ответ RDAP");
    const auto klass=response.value("objectClassName","");
    std::vector<Fact> facts;
    if(target.kind==LookupKind::asn){
        if(klass!="autnum")bad("Ответ RDAP не является записью ASN");
        auto first=json_u32(response.at("startAutnum")),last=json_u32(response.at("endAutnum"));
        if(first>last||target.asn<first||target.asn>last)bad("Ответ RDAP не соответствует запросу ASN");
        field(facts,"RDAP range","AS"+std::to_string(first)+" — AS"+std::to_string(last));
    }else{
        if(klass!="ip network")bad("Ответ RDAP не является записью IP");
        auto first=response.at("startAddress").get<std::string>(),last=response.at("endAddress").get<std::string>();
        if(target.kind==LookupKind::ipv4){
            const auto a=strict_v4(first),b=strict_v4(last),n=strict_v4(target.canonical);if(a>b||n<a||n>b)bad("Ответ RDAP не содержит запрошенный IP");
        }else{
            const auto a=strict_v6(first).address,b=strict_v6(last).address,n=strict_v6(target.canonical).address;
            if(a>b||n<a||n>b)bad("Ответ RDAP не содержит запрошенный IP");
        }
        field(facts,"RDAP range",first+" — "+last);
    }
    field(facts,"RDAP handle",clean(response,"handle"));field(facts,"RDAP name",clean(response,"name"));field(facts,"RDAP type",clean(response,"type"));
    auto country=clean(response,"country",2);if(country.size()==2&&std::all_of(country.begin(),country.end(),[](char c){return c>='A'&&c<='Z';}))field(facts,"RDAP country",country+" · страна регистрации, не геолокация");
    if(auto status=response.find("status");status!=response.end()&&status->is_array()&&status->size()<=32){
        std::string labels;for(auto& item:*status){if(!item.is_string())continue;auto v=item.get<std::string>();if(v.empty()||v.size()>40||!std::all_of(v.begin(),v.end(),[](unsigned char c){return std::isalnum(c)||c==' '||c=='-';}))continue;if(!labels.empty())labels+=", ";labels+=v;}field(facts,"RDAP status",labels);
    }
    return facts;
}
std::vector<Fact> ripe_network_info(const Json& response,const LookupTarget& target){
    if(target.kind==LookupKind::asn||!target.public_scope)bad("BGP-проверка требует публичный IP");
    if(!response.is_object()||response.value("status","")!="ok")bad("RIPEstat не подтвердил ответ");
    const auto& data=response.at("data");if(!data.is_object())bad("Некорректный результат RIPEstat");
    std::vector<Fact> facts;
    auto prefix=clean(data,"prefix",80);const auto& asns=data.at("asns");if(!asns.is_array()||asns.size()>128)bad("Некорректный список BGP ASN");
    if(prefix.empty()&&asns.empty())return {{"BGP","observed","RIPE RIS не видит объявленного префикса",0}};
    if(prefix.empty()||prefix.find('/')==std::string::npos)bad("Некорректный BGP-префикс");
    if(target.kind==LookupKind::ipv4){if(!Subnet4::parse(prefix).contains(strict_v4(target.canonical)))bad("BGP-префикс не содержит IP");}
    else if(!contains6(Subnet6::parse(prefix),strict_v6(target.canonical).address))bad("BGP-префикс не содержит IP");
    field(facts,"BGP prefix",prefix);std::set<std::uint32_t> seen;std::string numbers;
    for(const auto& a:asns){auto n=json_u32(a);if(n==0||!seen.insert(n).second)continue;if(!numbers.empty())numbers+=", ";numbers+="AS"+std::to_string(n);}
    field(facts,"BGP origin",numbers.empty()?"Источник маршрута не подтверждён":numbers);return facts;
}
std::string parse_public_ip_response(const Json& response,LookupKind expected){
    if(!response.is_object()||!response.contains("ip")||!response["ip"].is_string())bad("Сервис IP не вернул адрес");
    auto target=parse_lookup_target(response["ip"].get<std::string>());
    if(target.kind!=expected||!target.public_scope)bad("Сервис IP вернул неподходящий адрес");
    return target.canonical;
}
}
