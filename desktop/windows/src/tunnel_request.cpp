#include "contour/tunnel_request.hpp"
#include "contour/dns_health.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
void require(bool value,const char* why){if(!value)throw std::invalid_argument(why);}
void only(const Json& j,std::initializer_list<const char*> fields){
    require(j.is_object(),"Invalid tunnel request object");
    for(auto it=j.begin();it!=j.end();++it)require(std::any_of(fields.begin(),fields.end(),[&](const char* key){return it.key()==key;}),"Unknown tunnel request field");
}
std::string field(const Json& j,const char* key,std::size_t max,bool optional=false){
    if(optional&&!j.contains(key))return {};
    require(j.contains(key)&&j.at(key).is_string(),"Missing or invalid tunnel field");
    auto value=j.at(key).get<std::string>();require(value.size()<=max,"Tunnel field limit");return value;
}
std::vector<std::string> list(const Json& j,const char* key,std::size_t count,std::size_t length){
    require(j.contains(key)&&j.at(key).is_array()&&j.at(key).size()<=count,"Tunnel array limit");
    std::vector<std::string> values;
    for(const auto& x:j.at(key)){require(x.is_string(),"Invalid tunnel array item");auto value=x.get<std::string>();require(!value.empty()&&value.size()<=length,"Tunnel item length");values.push_back(std::move(value));}
    return values;
}
GatewayProfile profile(const std::string& raw){auto value=GatewayProfile::parse(raw);require(value.protocol!="direct","Server profile required");return value;}

}
TunnelOptions parse_tunnel_request(const Json& request,const Json& registry,const std::string& name,const std::string& guid,const ProcessVerifier& verify_process,const LocalModuleVerifier& verify_module){
    only(request,{"schema","fallback","fallback_profile","dns","dns_via_default","cards"});
    require(request.value("schema",0)==1,"Unknown tunnel request schema");
    TunnelOptions result;result.interface_name=name;result.guid=guid;
    const auto fallback=field(request,"fallback",12),fallback_uri=field(request,"fallback_profile",4096,true);
    if(fallback=="direct"){require(fallback_uri.empty(),"Unexpected default server");result.default_exit=GatewayProfile::parse("direct");result.allow_direct_default=true;}
    else if(fallback=="server")result.default_exit=profile(fallback_uri);
    else require(fallback=="block"&&fallback_uri.empty(),"Invalid default route");
    auto dns=field(request,"dns",20);
    if(dns=="cloudflare")result.doh_url="https://cloudflare-dns.com/dns-query";
    else if(dns=="google")result.doh_url="https://dns.google/dns-query";
    else if(dns=="system"){require(fallback=="direct","System DNS requires direct defaults");result.system_common_dns=true;}
    else throw std::invalid_argument("Unknown common DNS provider");
    require(request.contains("dns_via_default")&&request.at("dns_via_default").is_boolean(),"Common DNS route required");
    if(request.at("dns_via_default").get<bool>()){
        require(!result.system_common_dns&&fallback=="server"&&result.default_exit.has_value(),"Common DNS requires selected default server");result.dns_exit=*result.default_exit;
    }else{result.dns_exit=GatewayProfile::parse("direct");result.allow_direct_dns=true;}
    require(request.contains("cards")&&request.at("cards").is_array()&&request.at("cards").size()>0&&request.at("cards").size()<=128,"No enabled routing cards or card limit");
    std::map<std::string,std::pair<unsigned short,std::string>> modules;std::set<unsigned short> used_ports;std::set<std::string> card_ids;
    for(const auto& card:request.at("cards")){
        only(card,{"mode","executables","domains","profile","provider","dns_transport","dns_endpoint","port","reserves","rotation_seconds","score_best","card_id"});
        auto mode=field(card,"mode",20),uri=field(card,"profile",4096,true),provider=field(card,"provider",80,true);const auto transport=card.contains("dns_transport")?field(card,"dns_transport",3):std::string("doh");
        require((transport=="doh"||transport=="dot"||transport=="doq")&&(mode=="smart-dns"||(!card.contains("dns_transport")&&!card.contains("dns_endpoint"))),"Invalid Smart DNS transport");
        auto card_id=field(card,"card_id",80,true);if(card.contains("card_id"))require(valid_route_card_id(card_id)&&card_ids.insert(card_id).second,"Invalid or repeated card ID");
        auto paths=list(card,"executables",32,1024),domains=list(card,"domains",64,253);
        for(auto& path:paths)path=verify_process(path);
        for(auto& domain:domains){domain=normalize_card_domain(domain);auto ns=private_domain_namespace(domain);
            if(!ns.empty())require(mode=="block"||(mode=="tor"&&ns=="onion")||(mode=="i2p"&&ns=="i2p"),"Private name requires matching Tor/I2P card");
            else require(mode!="i2p","I2P card cannot include clearnet domains");}
        require(!paths.empty()||!domains.empty(),"Routing card requires executable or domain");
        std::optional<GatewayProfile> exit;bool tcp_only=false;std::vector<GatewayProfile> reserves;std::string private_namespace;
        require(mode=="server"||(!card.contains("reserves")&&!card.contains("rotation_seconds")&&!card.contains("score_best")),"Reserve policy requires a server card");
        unsigned rotation=0;bool score=false;
        if(card.contains("rotation_seconds")){
            require(card["rotation_seconds"].is_number_unsigned(),"Invalid rotation type");
            const auto value=card["rotation_seconds"].get<std::uint64_t>();require(value<=21600&&valid_card_rotation(static_cast<unsigned>(value)),"Invalid rotation interval");rotation=static_cast<unsigned>(value);
        }
        if(card.contains("score_best")){require(card["score_best"].is_boolean(),"Invalid score policy type");score=card["score_best"].get<bool>();}
        require(!(rotation&&score)&&(!(rotation||score)||card.contains("reserves")),"Rotation requires selected reserves and exclusive policy");
        if(mode=="block"||mode=="direct"){
            require(uri.empty()&&provider.empty()&&!card.contains("port"),"Unexpected routing card endpoint");
            if(mode=="direct")exit=GatewayProfile::parse("direct");
        }else if(mode=="server"){
            require(provider.empty()&&!card.contains("port"),"Unexpected server card metadata");exit=profile(uri);
            if(card.contains("reserves")){auto selected=list(card,"reserves",16,4096);require(!selected.empty(),"Empty automatic reserve list");std::set<std::string> unique{exit->outbound().dump()};for(const auto& raw:selected){auto p=profile(raw);require(unique.insert(p.outbound().dump()).second,"Duplicate reserve server");reserves.push_back(std::move(p));}}
        }else if(mode=="smart-dns"){
            require(uri.empty()&&!provider.empty()&&!domains.empty()&&!card.contains("port"),"Smart DNS card requires provider and domains");
            std::string endpoint;for(const auto& p:registry.at("providers"))if(p.value("id","")==provider){endpoint=p.at("protocols").value(transport,"");break;}
            if(custom_dns_id(provider)){
                auto custom=field(card,"dns_endpoint",512);auto canonical=canonical_custom_dns_endpoint(parse_custom_dns_endpoint(custom,transport));require(custom==canonical&&(endpoint.empty()||endpoint==custom),"Custom DNS endpoint mismatch");endpoint=custom;
            }else{require(!provider.starts_with("custom-dns-")&&!card.contains("dns_endpoint"),"Custom endpoint forbidden for registry provider");require(!endpoint.empty(),"Selected Smart DNS provider unavailable");}
            if(transport!="doh")(void)parse_secure_dns_endpoint(endpoint,transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq);
            result.smart_dns.push_back({provider,endpoint,domains,transport});exit=GatewayProfile::parse("direct");
        }else if(mode=="dpi"||mode=="tor"||mode=="i2p"){
            require(uri.empty()&&provider.empty()&&card.contains("port")&&card.at("port").is_number_unsigned(),"Local module requires verified port");
            const auto number=card.at("port").get<std::uint64_t>();require(number>0&&number<=65535,"Invalid local module port");auto port=static_cast<unsigned short>(number);
            auto it=modules.find(mode);
            if(it==modules.end()){
                require(used_ports.insert(port).second,"Conflicting local modules");
                auto exe=normalize_process_route_path(verify_module(mode,port));result.internal_direct.push_back(exe);modules.emplace(mode,std::make_pair(port,exe));
            }else require(it->second.first==port,"Conflicting module listener");
            exit=GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(port));tcp_only=true;if(mode=="tor")private_namespace="onion";else if(mode=="i2p")private_namespace="i2p";
        }else throw std::invalid_argument("Unsupported card mode in system tunnel");
        if(paths.empty())result.cards.push_back({"",exit,domains,tcp_only,reserves,private_namespace,rotation,score,card_id});
        else for(const auto& path:paths)result.cards.push_back({path,exit,domains,tcp_only,reserves,private_namespace,rotation,score,card_id});
    }
    validate_tunnel_options(result);return result;
}
}
