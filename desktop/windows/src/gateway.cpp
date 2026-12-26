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
    if(input.size()>4096)invalid();auto fragment=input.find('#');if(fragment!=std::string::npos)input.resize(fragment);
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
        auto take=[&](const std::string& key,const std::string& fallback=std::string{}){
            auto it=opts.find(key);if(it==opts.end())return fallback;auto value=std::move(it->second);opts.erase(it);return value;
        };
        if(!uuid_ok(p.user)||take("encryption","none")!="none")invalid();
        p.security=take("security");if(p.security!="tls"&&p.security!="reality")invalid();
        p.transport=take("type","tcp");if(p.transport=="raw")p.transport="tcp";
        if(p.transport!="tcp"&&p.transport!="ws"&&p.transport!="grpc"&&p.transport!="xhttp"&&p.transport!="httpupgrade")invalid();
        p.sni=take("sni",p.host);if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos)invalid();
        p.flow=take("flow");if(!p.flow.empty()&&(p.flow!="xtls-rprx-vision"||p.transport!="tcp"))invalid();
        p.fingerprint=take("fp");if(!p.fingerprint.empty()&&p.fingerprint!="chrome"&&p.fingerprint!="firefox"&&p.fingerprint!="edge"&&p.fingerprint!="safari"&&p.fingerprint!="ios"&&p.fingerprint!="android"&&p.fingerprint!="random"&&p.fingerprint!="randomized")invalid();
        if(p.security=="reality"){
            if(p.transport=="ws"||p.transport=="httpupgrade"||p.fingerprint.empty())invalid();
            p.server_key=take("pbk");p.short_id=take("sid");p.spider_path=take("spx","/");
            if(p.server_key.size()!=43||std::string("AEIMQUYcgkosw048").find(p.server_key.back())==std::string::npos||!std::all_of(p.server_key.begin(),p.server_key.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-';}))invalid();
            if(p.short_id.size()>16||p.short_id.size()%2||!std::all_of(p.short_id.begin(),p.short_id.end(),[](unsigned char c){return std::isxdigit(c)!=0;}))invalid();
            if(p.spider_path.empty()||p.spider_path.front()!='/'||!bounded(p.spider_path,1024))invalid();
        }else{
            auto protocols=take("alpn");while(!protocols.empty()){
                auto comma=protocols.find(',');auto name=protocols.substr(0,comma);
                if(name!="h2"&&name!="http/1.1"&&name!="h3")invalid();
                if(std::find(p.alpn.begin(),p.alpn.end(),name)!=p.alpn.end())invalid();p.alpn.push_back(name);
                if(comma==std::string::npos)break;protocols.erase(0,comma+1);if(protocols.empty())invalid();
            }
            if(p.transport=="grpc"&&!p.alpn.empty()&&p.alpn[0]!="h2")invalid();
        }
        if(p.transport=="tcp"){
            if(take("headerType","none")!="none")invalid();
        }else if(p.transport=="grpc"){
            p.service=take("serviceName");if(p.service.size()>512||!std::all_of(p.service.begin(),p.service.end(),[](unsigned char c){return std::isalnum(c)||c=='_'||c=='-'||c=='.'||c=='/';}))invalid();
            p.mode=take("mode","gun");if(p.mode!="gun"&&p.mode!="multi")invalid();
            p.transport_host=take("authority");if(!p.transport_host.empty()&&!host_ok(p.transport_host))invalid();
        }else{
            p.transport_host=take("host");if(!p.transport_host.empty()&&!host_ok(p.transport_host))invalid();
            p.transport_path=take("path","/");if(p.transport_path.empty()||p.transport_path.front()!='/'||!bounded(p.transport_path,1024))invalid();
            if(p.transport=="xhttp"){p.mode=take("mode","auto");if(p.mode!="auto"&&p.mode!="packet-up"&&p.mode!="stream-up"&&p.mode!="stream-one")invalid();}
        }
        if(!opts.empty())invalid();
    }else if(!opts.empty())invalid();
    return p;
}
Json GatewayProfile::outbound()const{
    if(protocol=="direct")return {{"tag","selected"},{"protocol","freedom"},{"settings",Json::object()}};
    if(protocol=="socks5"||protocol=="http"){Json server={{"address",host},{"port",port}};if(!user.empty())server["users"]=Json::array({Json{{"user",user},{"pass",password}}});return {{"tag","selected"},{"protocol",protocol=="socks5"?"socks":"http"},{"settings",{{"servers",Json::array({server})}}}};}
    if(protocol=="vless"){Json u={{"id",user},{"encryption","none"}};if(!flow.empty())u["flow"]=flow;
        Json stream={{"network",transport},{"security",security}};
        Json secure={{"serverName",sni}};if(!fingerprint.empty())secure["fingerprint"]=fingerprint;
        if(security=="reality"){
            secure["password"]=server_key;secure["shortId"]=short_id;secure["spiderX"]=spider_path;stream["realitySettings"]=secure;
        }else{
            if(!alpn.empty())secure["alpn"]=alpn;stream["tlsSettings"]=secure;
        }
        if(transport=="grpc")stream["grpcSettings"]={{"serviceName",service},{"authority",transport_host},{"multiMode",mode=="multi"}};
        else if(transport=="ws"||transport=="xhttp"||transport=="httpupgrade"){
            Json settings={{"path",transport_path}};if(!transport_host.empty())settings["host"]=transport_host;
            if(transport=="xhttp")settings["mode"]=mode;
            stream[transport=="ws"?"wsSettings":transport=="xhttp"?"xhttpSettings":"httpupgradeSettings"]=settings;
        }
        return {{"tag","selected"},{"protocol","vless"},{"settings",{{"vnext",Json::array({Json{{"address",host},{"port",port},{"users",Json::array({u})}}})}}},{"streamSettings",stream}};
    }
    invalid();
}
Json gateway_config(const GatewayProfile& p,unsigned short port,const std::string& u,const std::string& pass,GatewayIngress ingress){
    if(!port||!bounded(u,255)||!bounded(pass,255)||pass.size()<16)invalid();
    Json inbound={{"tag","local"},{"listen","127.0.0.1"},{"port",port},{"protocol","socks"},{"settings",{{"auth","password"},{"accounts",Json::array({Json{{"user",u},{"pass",pass}}})},{"udp",false}}}};
    if(ingress==GatewayIngress::http){inbound["protocol"]="http";inbound["settings"]={{"users",Json::array({Json{{"user",u},{"pass",pass}}})},{"allowTransparent",false}};}
    // An unmatched request is never sent directly. Only the explicitly chosen exit is selected.
    return {{"log",{{"loglevel","none"}}},{"inbounds",Json::array({inbound})},{"outbounds",Json::array({Json{{"tag","deny"},{"protocol","blackhole"}},p.outbound()})},{"routing",{{"domainStrategy","AsIs"},{"rules",Json::array({Json{{"type","field"},{"inboundTag",Json::array({"local"})},{"outboundTag","selected"}}})}}}};
}
}
