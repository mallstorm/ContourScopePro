#include "contour/gateway.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void invalid(){throw std::invalid_argument("Unsupported or invalid proxy profile");}
bool bounded(const std::string& s,std::size_t n){return !s.empty()&&s.size()<=n&&std::all_of(s.begin(),s.end(),[](unsigned char x){return x>=33&&x<=126;});}
bool host_ok(const std::string& s){return bounded(s,253)&&std::all_of(s.begin(),s.end(),[](unsigned char x){return std::isalnum(x)||x=='.'||x=='-'||x==':';});}
bool uuid_ok(const std::string& s){if(s.size()!=36)return false;for(std::size_t i=0;i<s.size();++i){if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!std::isxdigit(static_cast<unsigned char>(s[i])))return false;}return true;}
unsigned short port_of(const std::string& s){unsigned p=0;auto r=std::from_chars(s.data(),s.data()+s.size(),p);if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||!p||p>65535)invalid();return static_cast<unsigned short>(p);}
std::string decode(std::string s){std::string out;for(std::size_t i=0;i<s.size();++i){if(s[i]=='%'){if(i+2>=s.size())invalid();unsigned n=0;auto r=std::from_chars(s.data()+i+1,s.data()+i+3,n,16);if(r.ec!=std::errc{}||r.ptr!=s.data()+i+3||n<33||n>126)invalid();out+=static_cast<char>(n);i+=2;}else out+=s[i];}return out;}
}
GatewayProfile GatewayProfile::parse(std::string input){
    input=trim(std::move(input));if(input=="direct")return {"direct"};
    if(!bounded(input,4096))invalid();const auto split=input.find("://");if(split==std::string::npos)invalid();
    GatewayProfile p;p.protocol=input.substr(0,split);if(p.protocol!="socks5"&&p.protocol!="http"&&p.protocol!="vless")invalid();
    auto authority=input.substr(split+3);auto hash=authority.find('#');if(hash!=std::string::npos)authority.resize(hash);
    std::map<std::string,std::string> opts;auto q=authority.find('?');
    if(q!=std::string::npos){auto tail=authority.substr(q+1);authority.resize(q);while(!tail.empty()){auto amp=tail.find('&');auto e=tail.substr(0,amp);auto eq=e.find('=');if(eq==std::string::npos||!opts.emplace(decode(e.substr(0,eq)),decode(e.substr(eq+1))).second)invalid();if(amp==std::string::npos)break;tail.erase(0,amp+1);}}
    if(authority.find('/')!=std::string::npos)invalid();
    auto at=authority.rfind('@');if(at!=std::string::npos){auto auth=authority.substr(0,at);authority.erase(0,at+1);if(p.protocol=="vless")p.user=decode(auth);else {auto colon=auth.find(':');if(colon==std::string::npos)invalid();p.user=decode(auth.substr(0,colon));p.password=decode(auth.substr(colon+1));if(!bounded(p.user,255)||!bounded(p.password,255))invalid();}}
    auto colon=authority.rfind(':');if(colon==std::string::npos)invalid();
    p.host=authority.substr(0,colon);if(p.host.starts_with("[")&&p.host.ends_with("]"))p.host=p.host.substr(1,p.host.size()-2);else if(p.host.find(':')!=std::string::npos)invalid();
    if(!host_ok(p.host))invalid();p.port=port_of(authority.substr(colon+1));
    if(p.protocol=="vless"){
        if(!uuid_ok(p.user)||opts["security"]!="tls"||(opts.contains("type")&&opts["type"]!="tcp")||(opts.contains("encryption")&&opts["encryption"]!="none"))invalid();
        p.sni=opts.contains("sni")?opts["sni"]:p.host;if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos)invalid();
        if(opts.contains("flow"))p.flow=opts["flow"];if(!p.flow.empty()&&p.flow!="xtls-rprx-vision")invalid();
        for(auto& [name,value]:opts)if(name!="security"&&name!="type"&&name!="encryption"&&name!="sni"&&name!="flow")invalid();
    }else if(!opts.empty())invalid();
    return p;
}
Json GatewayProfile::outbound()const{
    if(protocol=="direct")return {{"tag","selected"},{"protocol","freedom"},{"settings",Json::object()}};
    if(protocol=="socks5"||protocol=="http"){Json server={{"address",host},{"port",port}};if(!user.empty())server["users"]=Json::array({Json{{"user",user},{"pass",password}}});return {{"tag","selected"},{"protocol",protocol=="socks5"?"socks":"http"},{"settings",{{"servers",Json::array({server})}}}};}
    if(protocol=="vless"){Json u={{"id",user},{"encryption","none"}};if(!flow.empty())u["flow"]=flow;
        return {{"tag","selected"},{"protocol","vless"},{"settings",{{"vnext",Json::array({Json{{"address",host},{"port",port},{"users",Json::array({u})}}})}}},{"streamSettings",{{"network","tcp"},{"security","tls"},{"tlsSettings",{{"serverName",sni}}}}}};
    }
    invalid();
}
Json gateway_config(const GatewayProfile& p,unsigned short port,const std::string& u,const std::string& pass){
    if(!port||!bounded(u,255)||!bounded(pass,255)||pass.size()<16)invalid();
    Json inbound={{"tag","local"},{"listen","127.0.0.1"},{"port",port},{"protocol","socks"},{"settings",{{"auth","password"},{"accounts",Json::array({Json{{"user",u},{"pass",pass}}})},{"udp",false}}}};
    // An unmatched request is never sent directly. Only the explicitly chosen exit is selected.
    return {{"log",{{"loglevel","none"}}},{"inbounds",Json::array({inbound})},{"outbounds",Json::array({Json{{"tag","deny"},{"protocol","blackhole"}},p.outbound()})},{"routing",{{"domainStrategy","AsIs"},{"rules",Json::array({Json{{"type","field"},{"inboundTag",Json::array({"local"})},{"outboundTag","selected"}}})}}}};
}
}
