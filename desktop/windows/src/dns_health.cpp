#include "contour/dns_health.hpp"
#include "contour/tunnel_plan.hpp"
#include "contour/subscription.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <string_view>
namespace contour {
namespace {
unsigned byte(const std::string& s,std::size_t at){if(at>=s.size())throw std::invalid_argument("DNS: truncated message");return static_cast<unsigned char>(s[at]);}
unsigned word(const std::string& s,std::size_t at){return (byte(s,at)<<8)|byte(s,at+1);}
void emit(std::string& s,unsigned n){s.push_back(static_cast<char>((n>>8)&255));s.push_back(static_cast<char>(n&255));}
std::string name(const std::string& msg,std::size_t& cursor){
    std::string out;auto pos=cursor;bool jumped=false;unsigned steps=0;
    while(++steps<=128){
        auto n=byte(msg,pos++);
        if(n==0){if(!jumped)cursor=pos;return out;}
        if((n&0xc0)==0xc0){
            auto ptr=((n&63)<<8)|byte(msg,pos++);
            if(ptr>=pos-2)throw std::invalid_argument("DNS: invalid compression pointer");
            if(!jumped)cursor=pos;
            jumped=true;pos=ptr;continue;
        }
        if(n>63||pos+n>msg.size()||out.size()+n+1>253)throw std::invalid_argument("DNS: invalid label");
        if(!out.empty())out.push_back('.');
        for(unsigned j=0;j<n;++j){
            auto c=byte(msg,pos++);
            if(c<33||c>126||c=='.')throw std::invalid_argument("DNS: invalid name");
            out.push_back(static_cast<char>(c>='A'&&c<='Z'?c+32:c));
        }
    }
    throw std::invalid_argument("DNS: compression limit");
}
struct Record{std::string owner,alias;unsigned type=0,klass=0,length=0;std::size_t offset=0;};
}
std::string dns_wire_query(std::string domain,std::uint16_t type){
    if(type!=1&&type!=28)throw std::invalid_argument("DNS: unsupported query type");
    domain=normalize_route_domain(std::move(domain));if(!private_domain_namespace(domain).empty()||domain.empty()||domain.find('*')!=std::string::npos)throw std::invalid_argument("DNS: concrete domain required");
    std::string q;emit(q,0);emit(q,0x0100);emit(q,1);emit(q,0);emit(q,0);emit(q,0);
    std::size_t start=0;
    while(start<domain.size()){
        auto end=domain.find('.',start);if(end==std::string::npos)end=domain.size();
        auto length=end-start;if(!length||length>63)throw std::invalid_argument("DNS: invalid label");
        q.push_back(static_cast<char>(length));q.append(domain,start,length);start=end+1;
    }
    q.push_back(0);emit(q,type);emit(q,1);return q;
}
DnsWireAnswer dns_wire_answer(const std::string& q,const std::string& reply){
    if(reply.size()<12||reply.size()>65535||q.size()<17)throw std::invalid_argument("DNS: invalid packet size");
    std::size_t qpos=12,rpos=12;auto target=name(q,qpos);auto type=word(q,qpos);
    if(word(q,qpos+2)!=1||(type!=1&&type!=28)||qpos+4!=q.size()||word(q,4)!=1)throw std::invalid_argument("DNS: invalid query");
    auto flags=word(reply,2);
    if(word(q,0)!=word(reply,0)||(flags&0x8000)==0||(flags&0x7800)!=0||word(reply,4)!=1||name(reply,rpos)!=target||word(reply,rpos)!=type||word(reply,rpos+2)!=1)
        throw std::invalid_argument("DNS: response does not match query");
    rpos+=4;DnsWireAnswer report;report.rcode=flags&15;report.truncated=(flags&0x0200)!=0;
    if(report.truncated)return report;
    unsigned answers=word(reply,6),others=word(reply,8)+word(reply,10);
    if(answers+others>2048)throw std::invalid_argument("DNS: resource record limit");
    std::vector<Record> records;
    for(unsigned i=0;i<answers+others;++i){
        Record r;r.owner=name(reply,rpos);r.type=word(reply,rpos);r.klass=word(reply,rpos+2);
        (void)word(reply,rpos+6);r.length=word(reply,rpos+8);
        if(i>=answers&&r.type==41)report.rcode|=byte(reply,rpos+4)<<4;
        rpos+=10;r.offset=rpos;
        if(rpos+r.length>reply.size())throw std::invalid_argument("DNS: invalid resource length");
        if(i<answers&&r.klass==1&&r.type==5){auto npos=rpos;r.alias=name(reply,npos);if(npos!=rpos+r.length||r.alias.empty())throw std::invalid_argument("DNS: invalid CNAME");}
        const auto length=r.length;
        if(i<answers)records.push_back(std::move(r));
        rpos+=length;
    }
    if(rpos!=reply.size())throw std::invalid_argument("DNS: trailing bytes");
    if(report.rcode!=0)return report;
    std::set<std::string> reachable{target};
    for(unsigned iteration=0;iteration<16;++iteration){
        bool progress=false;
        for(const auto& r:records)if(r.klass==1&&r.type==5&&reachable.contains(r.owner))
            progress|=reachable.insert(r.alias).second;
        if(!progress)break;
        if(iteration==15)throw std::invalid_argument("DNS: alias chain too long");
    }
    for(const auto& r:records)if(r.klass==1&&r.type==type&&reachable.contains(r.owner)){
        if(r.length!=(type==1?4u:16u))throw std::invalid_argument("DNS: invalid address record");
        if(type==1){std::uint32_t ip=0;for(unsigned i=0;i<4;++i)ip=(ip<<8)|byte(reply,r.offset+i);report.values.push_back(Subnet4::text(ip));}
        else{std::array<unsigned char,16> ip{};for(unsigned i=0;i<16;++i)ip[i]=static_cast<unsigned char>(byte(reply,r.offset+i));report.values.push_back(Subnet6::text(ip));}
        ++report.addresses;
    }
    return report;
}
SecureDnsEndpoint parse_secure_dns_endpoint(std::string input,SecureDnsTransport transport,bool public_only){
    if(transport==SecureDnsTransport::doh){
        input=trim(std::move(input));if(input.size()>512||!input.starts_with("https://")||input.find_first_of("?#@\\%")!=std::string::npos)throw std::invalid_argument("DoH: HTTPS URL без параметров, фрагмента или учётных данных");
        auto url=Url::parse(input);if(url.port==53||url.path=="/"||url.path.find("//")!=std::string::npos||!std::all_of(url.path.begin(),url.path.end(),[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='/'||c=='-'||c=='_'||c=='.'||c=='~';}))throw std::invalid_argument("DoH: укажите точный HTTPS путь");
        std::size_t start=1;while(start<url.path.size()){auto end=url.path.find('/',start);auto segment=url.path.substr(start,end==std::string::npos?std::string::npos:end-start);if(segment=="."||segment=="..")throw std::invalid_argument("DoH: недопустимый сегмент пути");if(end==std::string::npos)break;start=end+1;}
        if(public_only&&(!private_domain_namespace(url.host).empty()||!(public_source_hostname(url.host)||public_source_ipv4(url.host)||public_source_ipv6(url.host))))throw std::invalid_argument("DoH: требуется публичный адрес");
        return {transport,url.host,url.port,{},url.path};
    }
    input=trim(std::move(input));if(input.empty()||input.size()>300)throw std::invalid_argument("Некорректный адрес DoT/DoQ");
    const std::string prefix=transport==SecureDnsTransport::dot?"tls://":"quic://";
    if(input.starts_with(prefix))input.erase(0,prefix.size());
    if(input.empty()||input.find_first_of("/?#@\\")!=std::string::npos)throw std::invalid_argument("DoT/DoQ: только адрес и порт");
    bool explicit_port=false;
    if(input.front()=='['){auto end=input.find(']');if(end==std::string::npos)throw std::invalid_argument("DoT/DoQ: IPv6 требует скобки");explicit_port=end+1<input.size();}
    else{auto colons=std::count(input.begin(),input.end(),':');if(colons>1)input="["+input+"]";else explicit_port=colons==1;}
    auto url=Url::parse("https://"+input+"/");
    if(public_only&&(!private_domain_namespace(url.host).empty()||!(public_source_hostname(url.host)||public_source_ipv4(url.host)||public_source_ipv6(url.host))))throw std::invalid_argument("DoT/DoQ: ожидается публичный адрес");
    return {transport,url.host,explicit_port?url.port:static_cast<unsigned short>(853)};
}
bool custom_dns_id(const std::string& id) noexcept{
    constexpr std::string_view prefix="custom-dns-";if(!id.starts_with(prefix)||id.size()!=prefix.size()+36)return false;
    for(std::size_t i=0;i<36;++i){auto c=id[prefix.size()+i];if(i==8||i==13||i==18||i==23){if(c!='-')return false;}else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;}return true;
}
SecureDnsEndpoint parse_custom_dns_endpoint(const std::string& raw,const std::string& transport,bool public_only){
    if(transport!="doh"&&transport!="dot")throw std::invalid_argument("Свой DNS: поддерживаются DoH и DoT");
    auto endpoint=parse_secure_dns_endpoint(raw,transport=="doh"?SecureDnsTransport::doh:SecureDnsTransport::dot,public_only);
    if(endpoint.port==53)throw std::invalid_argument("Порт 53 занят системным DNS");endpoint.strict_public_bootstrap=true;return endpoint;
}
std::string canonical_custom_dns_endpoint(const SecureDnsEndpoint& endpoint){
    auto host=endpoint.host.find(':')==std::string::npos?endpoint.host:"["+endpoint.host+"]";
    if(endpoint.transport==SecureDnsTransport::doh)return "https://"+host+(endpoint.port==443?std::string{}:":"+std::to_string(endpoint.port))+endpoint.https_path;
    if(endpoint.transport==SecureDnsTransport::dot)return "tls://"+host+":"+std::to_string(endpoint.port);
    throw std::invalid_argument("Свой DNS: неподдерживаемый транспорт");
}
CustomDnsProfile validate_custom_dns_profile(CustomDnsProfile profile){
    profile.name=trim(std::move(profile.name));
    if(!custom_dns_id(profile.id)||profile.name.empty()||profile.name.size()>128||std::any_of(profile.name.begin(),profile.name.end(),[](unsigned char c){return c<32||c==127;}))throw std::invalid_argument("Свой DNS: недопустимый ID или название");
    profile.endpoint=canonical_custom_dns_endpoint(parse_custom_dns_endpoint(profile.endpoint,profile.transport));return profile;
}
std::vector<CustomDnsProfile> decode_custom_dns_profiles(const Json& list){
    if(!list.is_array()||list.size()>32)throw std::invalid_argument("Свой DNS: не больше 32 профилей");
    std::vector<CustomDnsProfile> profiles;std::set<std::string> ids;std::set<std::pair<std::string,std::string>> endpoints;
    for(const auto& row:list){
        if(!row.is_object()||row.size()!=4)throw std::invalid_argument("Свой DNS: неверная запись");
        CustomDnsProfile p{row.at("id").get<std::string>(),row.at("name").get<std::string>(),row.at("transport").get<std::string>(),row.at("endpoint").get<std::string>()};auto checked=validate_custom_dns_profile(p);
        if(p.name!=checked.name||p.endpoint!=checked.endpoint||!ids.insert(p.id).second||!endpoints.emplace(p.transport,p.endpoint).second)throw std::invalid_argument("Свой DNS: повтор или ненормализованная запись");
        profiles.push_back(std::move(checked));
    }return profiles;
}
Json encode_custom_dns_profiles(const std::vector<CustomDnsProfile>& profiles){
    Json out=Json::array();for(auto p:profiles){p=validate_custom_dns_profile(std::move(p));out.push_back({{"id",p.id},{"name",p.name},{"transport",p.transport},{"endpoint",p.endpoint}});} (void)decode_custom_dns_profiles(out);return out;
}
Json merge_custom_dns_registry(Json registry,const std::vector<CustomDnsProfile>& profiles){
    validate_dns_registry(registry);auto checked=decode_custom_dns_profiles(encode_custom_dns_profiles(profiles));if(registry.at("providers").size()+checked.size()>128)throw std::invalid_argument("Слишком много DNS провайдеров");
    for(const auto& p:checked)registry["providers"].push_back({{"id",p.id},{"name",p.name},{"enabled",false},{"protocols",{{p.transport,p.endpoint}}}});
    return registry;
}
static Json secure_dns_probe_config_impl(const SecureDnsEndpoint& endpoint,const std::string& domain,unsigned short port,bool scoped_route_builder){
    if(!scoped_route_builder&&(endpoint.strict_public_bootstrap||endpoint.transport==SecureDnsTransport::doh)&&!(public_source_ipv4(endpoint.pinned_peer)||public_source_ipv6(endpoint.pinned_peer)))throw std::invalid_argument("Свой DNS: необходим подтверждённый публичный IP");
    if(!port||!endpoint.port||endpoint.host.empty())throw std::invalid_argument("DoT/DoQ: недопустимый порт или адрес");
    auto address=(endpoint.host.find(':')!=std::string::npos?"["+endpoint.host+"]":endpoint.host)+":"+std::to_string(endpoint.port);
    auto valid=parse_secure_dns_endpoint(endpoint.transport==SecureDnsTransport::doh?canonical_custom_dns_endpoint(endpoint):address,endpoint.transport,false);if(valid.host!=endpoint.host||valid.port!=endpoint.port||valid.https_path!=endpoint.https_path)throw std::invalid_argument("DoT/DoQ: некорректный адрес");
    auto target=normalize_route_domain(domain);if(target.ends_with(".onion")||target.ends_with(".i2p"))throw std::invalid_argument("Частное имя не отправляется внешнему DNS");
    Json secure={{"type",endpoint.transport==SecureDnsTransport::doh?"https":endpoint.transport==SecureDnsTransport::dot?"tls":"quic"},{"tag","selected"},{"server",endpoint.host},{"server_port",endpoint.port},
                 {"tls",{{"enabled",true},{"server_name",endpoint.host},{"insecure",false}}}};
    if(endpoint.transport==SecureDnsTransport::doh)secure["path"]=endpoint.https_path;
    // Local name resolution is used only to bootstrap the named resolver itself.
    // User queries can match exactly one owned diagnostic domain and its A/AAAA.
    if(!endpoint.pinned_peer.empty()){
        if(!(public_source_ipv4(endpoint.pinned_peer)||public_source_ipv6(endpoint.pinned_peer)))throw std::invalid_argument("DoT/DoQ: public bootstrap address required");
        secure["server"]=endpoint.pinned_peer; // original endpoint hostname remains the TLS identity
    }else secure["domain_resolver"]="bootstrap";
    Json dns={{"servers",Json::array({Json{{"type","local"},{"tag","bootstrap"}},secure})},
              {"rules",Json::array({Json{{"domain",Json::array({target})},{"query_type",Json::array({"A","AAAA"})},{"action","route"},{"server","selected"},{"remove_client_subnet",true}},Json{{"action","reject"},{"method","default"}}})},
              {"final","selected"},{"disable_cache",true}};
    auto result=Json{{"log",{{"disabled",true}}},{"dns",dns},{"inbounds",Json::array({Json{{"type","direct"},{"tag","dns-probe"},{"listen","127.0.0.1"},{"listen_port",port},{"network","tcp"},{"override_address","127.0.0.1"},{"override_port",53}}})},
            {"outbounds",Json::array({Json{{"type","block"},{"tag","deny"}}})},{"route",{{"rules",Json::array({Json{{"inbound",Json::array({"dns-probe"})},{"action","hijack-dns"}}})},{"final","deny"},{"default_domain_resolver","bootstrap"}}}};
    if((endpoint.strict_public_bootstrap||endpoint.transport==SecureDnsTransport::doh)&&!endpoint.pinned_peer.empty()){result["dns"]["servers"]=Json::array({secure});result["route"].erase("default_domain_resolver");}return result;
}
Json secure_dns_probe_config(const SecureDnsEndpoint& endpoint,const std::string& domain,unsigned short port){return secure_dns_probe_config_impl(endpoint,domain,port,false);}
Json secure_dns_route_config(const SecureDnsEndpoint& endpoint,const std::vector<std::string>& domains,unsigned short port,bool fixture){
    if(!port||!endpoint.port||domains.empty()||domains.size()>128)throw std::invalid_argument("Invalid scoped DNS bridge");
    if(fixture){const bool owned_name=endpoint.transport==SecureDnsTransport::doh&&(endpoint.host=="contour-ci.example.com"||endpoint.host=="wrong.contour-ci.example.com");if((endpoint.host!="127.0.0.1"&&!owned_name)||endpoint.pinned_peer!="127.0.0.1")throw std::invalid_argument("Owned loopback DNS fixture required");}
    else if(!(public_source_ipv4(endpoint.pinned_peer)||public_source_ipv6(endpoint.pinned_peer)))throw std::invalid_argument("Public DNS bridge endpoint pin required");
    // Reuse the validated strict TLS settings; the serving bridge never has a system bootstrap resolver.
    auto original=endpoint;original.pinned_peer.clear();auto cfg=secure_dns_probe_config_impl(original,domains.front(),port,true);
    auto server=cfg["dns"]["servers"][1];server["server"]=endpoint.pinned_peer;server.erase("domain_resolver");
    Json exact=Json::array(),suffix=Json::array();
    for(const auto& raw:domains){auto domain=normalize_route_domain(raw);if(!private_domain_namespace(domain).empty())throw std::invalid_argument("Private namespace cannot use external DNS");exact.push_back(domain);suffix.push_back("."+domain);}
    cfg["dns"]["servers"]=Json::array({server});cfg["dns"]["rules"][0]["domain"]=exact;cfg["dns"]["rules"][0]["domain_suffix"]=suffix;
    cfg["route"].erase("default_domain_resolver");return cfg;
}
void validate_dns_registry(const Json& registry){
    if(!registry.is_object()||registry.value("version",0)!=1)throw std::invalid_argument("Неподдерживаемая версия реестра DNS");
    auto updated=registry.at("updated").get<std::string>();
    if(updated.size()!=20||updated[4]!='-'||updated[7]!='-'||updated[10]!='T'||updated.back()!='Z')throw std::invalid_argument("Некорректная дата реестра DNS");
    const auto& providers=registry.at("providers");if(!providers.is_array()||providers.empty()||providers.size()>128)throw std::invalid_argument("Недопустимое количество провайдеров DNS");
    std::set<std::string> ids;
    for(const auto& row:providers){
        auto id=row.at("id").get<std::string>(),name=row.at("name").get<std::string>();
        if(id.empty()||id.starts_with("custom-dns-")||id.size()>64||!std::all_of(id.begin(),id.end(),[](char x){return (x>='a'&&x<='z')||(x>='0'&&x<='9')||x=='-';})||!ids.insert(id).second||name.empty()||name.size()>256||!row.at("enabled").is_boolean())throw std::invalid_argument("Некорректная запись DNS");
        for(unsigned char ch:name)if(ch<32||ch==127)throw std::invalid_argument("Некорректное название DNS");
        const auto& protocols=row.at("protocols");auto endpoint=protocols.at("doh").get<std::string>();auto url=Url::parse(endpoint);
        if(!url.secure()||endpoint.find('#')!=std::string::npos||!(public_source_hostname(url.host)||public_source_ipv4(url.host)||public_source_ipv6(url.host)))throw std::invalid_argument("В реестре DNS ожидается публичный HTTPS DoH");
        for(const auto& [key,transport]:std::vector<std::pair<std::string,SecureDnsTransport>>{{"dot",SecureDnsTransport::dot},{"doq",SecureDnsTransport::doq}})if(protocols.contains(key)){if(!protocols.at(key).is_string())throw std::invalid_argument("Некорректная запись транспoрта DNS");(void)parse_secure_dns_endpoint(protocols.at(key).get<std::string>(),transport);}
        if(auto jt=row.find("domains");jt!=row.end()&&(!jt->is_array()||jt->size()>512||!std::all_of(jt->begin(),jt->end(),[](const Json& v){return v.is_string()&&v.get<std::string>().size()<=253;})))throw std::invalid_argument("Некорректные домены DNS");
    }
}

}
