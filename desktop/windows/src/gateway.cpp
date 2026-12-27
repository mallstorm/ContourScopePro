#include "contour/gateway.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void invalid(){throw std::invalid_argument("Unsupported or invalid proxy profile");}
bool bounded(const std::string& s,std::size_t n){return !s.empty()&&s.size()<=n&&std::all_of(s.begin(),s.end(),[](unsigned char x){return x>=33&&x<=126;});}
bool host_ok(const std::string& s){return bounded(s,253)&&std::all_of(s.begin(),s.end(),[](unsigned char x){return std::isalnum(x)||x=='.'||x=='-'||x==':';});}
bool uuid_ok(const std::string& s){if(s.size()!=36)return false;for(std::size_t i=0;i<s.size();++i){if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!std::isxdigit(static_cast<unsigned char>(s[i])))return false;}return true;}
unsigned short port_of(const std::string& s){unsigned p=0;auto r=std::from_chars(s.data(),s.data()+s.size(),p);if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||!p||p>65535)invalid();return static_cast<unsigned short>(p);}
std::string decode(std::string s){std::string out;for(std::size_t i=0;i<s.size();++i){if(s[i]=='%'){if(i+2>=s.size())invalid();unsigned n=0;auto r=std::from_chars(s.data()+i+1,s.data()+i+3,n,16);if(r.ec!=std::errc{}||r.ptr!=s.data()+i+3||n<33||n>126)invalid();out+=static_cast<char>(n);i+=2;}else out+=s[i];}return out;}
std::string decode_b64(std::string s){
    unsigned pad=0;while(!s.empty()&&s.back()=='='){s.pop_back();++pad;}
    if(s.empty()||pad>2||s.size()%4==1||(pad&&(s.size()+pad)%4!=0))invalid();
    unsigned acc=0,bits=0;std::string out;
    for(unsigned char c:s){int n=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:(c=='+'||c=='-')?62:(c=='/'||c=='_')?63:-1;
        if(n<0)invalid();acc=(acc<<6)|static_cast<unsigned>(n);bits+=6;
        if(bits>=8){bits-=8;out+=static_cast<char>((acc>>bits)&255);}
    }
    if(bits&&(acc&((1u<<bits)-1)))invalid();
    if(out.empty()||out.size()>4096)invalid();return out;
}

std::string wg_b64(std::string_view s){
    static constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned acc=0,bits=0;std::string out;for(unsigned char ch:s){acc=(acc<<8)|ch;bits+=8;while(bits>=6){bits-=6;out+=alphabet[(acc>>bits)&63];}}if(bits)out+=alphabet[(acc<<(6-bits))&63];while(out.size()%4)out+='=';return out;
}
std::string wg_key(std::string raw){
    std::string bytes;
    if(raw.size()==64&&std::all_of(raw.begin(),raw.end(),[](unsigned char c){return std::isxdigit(c)!=0;})){
        for(std::size_t i=0;i<raw.size();i+=2){unsigned n=0;auto r=std::from_chars(raw.data()+i,raw.data()+i+2,n,16);if(r.ec!=std::errc{})invalid();bytes+=static_cast<char>(n);}
    }else bytes=decode_b64(raw);
    if(bytes.size()!=32||std::all_of(bytes.begin(),bytes.end(),[](char c){return c==0;}))invalid();
    return wg_b64(bytes);
}
unsigned wg_number(const std::string& value,unsigned least,unsigned greatest){
    unsigned n=0;auto r=std::from_chars(value.data(),value.data()+value.size(),n);
    if(value.empty()||r.ec!=std::errc{}||r.ptr!=value.data()+value.size()||n<least||n>greatest)invalid();return n;
}
std::vector<std::string> wg_list(std::string value,std::size_t max){
    std::vector<std::string> out;while(!value.empty()){auto sep=value.find(',');auto part=trim(value.substr(0,sep));if(part.empty()||out.size()>=max)invalid();out.push_back(std::move(part));if(sep==std::string::npos)break;value.erase(0,sep+1);if(value.empty())invalid();}if(out.empty())invalid();return out;
}
std::string wg_ip(std::string value,bool subnet,bool local){
    if(!bounded(value,128)||value.find('%')!=std::string::npos)invalid();
    auto have_prefix=value.find('/')!=std::string::npos;
    if(subnet&&!have_prefix)invalid();
    if(!subnet&&!local&&have_prefix)invalid();
    if(have_prefix){
        auto slash=value.find('/');if(value.find('/',slash+1)!=std::string::npos)invalid();
        (void)wg_number(value.substr(slash+1),0,value.find(':')==std::string::npos?32:128);
    }
    if(value.find(':')!=std::string::npos){
        auto net=Subnet6::parse(value);if(subnet)return Subnet6::text(net.network)+"/"+std::to_string(net.prefix);
        if(net.address[0]==0xff||std::all_of(net.address.begin(),net.address.end(),[](unsigned char c){return c==0;}))invalid();
        return Subnet6::text(net.address);
    }
    auto net=Subnet4::parse(value);if(subnet)return net.cidr();if(net.address==0||(net.address>>24)>=224)invalid();return Subnet4::text(net.address);
}
std::vector<std::string> wg_ips(const std::string& value,std::size_t max,bool subnet,bool local){
    auto raw=wg_list(value,max);std::vector<std::string> out;std::set<std::string> seen;
    for(auto& s:raw){auto canonical=wg_ip(s,subnet,local);if(!seen.insert(canonical).second)invalid();out.push_back(std::move(canonical));}return out;
}
std::string wg_lower(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;}
std::string wg_take(std::map<std::string,std::string>& opts,const std::string& key,const std::string& fallback={}){
    auto it=opts.find(key);if(it==opts.end())return fallback;auto val=std::move(it->second);opts.erase(it);return val;
}
void wg_endpoint(GatewayProfile& p,std::string authority){
    auto colon=authority.rfind(':');if(colon==std::string::npos)invalid();
    p.host=authority.substr(0,colon);if(p.host.starts_with("[")&&p.host.ends_with("]"))p.host=p.host.substr(1,p.host.size()-2);else if(p.host.find(':')!=std::string::npos)invalid();
    if(!host_ok(p.host))invalid();if(p.host.find(':')!=std::string::npos)p.host=Subnet6::text(Subnet6::parse(p.host).address);
    p.port=port_of(authority.substr(colon+1));p.host=wg_lower(p.host);
}
GatewayProfile wg_profile(std::string endpoint,std::string private_key,std::map<std::string,std::string> opts){
    GatewayProfile p;p.protocol="wireguard";p.transport="wireguard";p.security="wireguard";wg_endpoint(p,std::move(endpoint));
    auto addr=wg_ips(wg_take(opts,"address"),4,false,true);
    auto allowed=wg_ips(wg_take(opts,"allowedips","0.0.0.0/0,::/0"),32,true,false);
    bool ipv6=std::any_of(addr.begin(),addr.end(),[](const std::string& s){return s.find(':')!=std::string::npos;}),ipv4=std::any_of(addr.begin(),addr.end(),[](const std::string& s){return s.find(':')==std::string::npos;});
    if(!std::any_of(allowed.begin(),allowed.end(),[&](const std::string& s){return s.find(':')!=std::string::npos?ipv6:ipv4;}))invalid();
    auto pub=wg_key(wg_take(opts,"publickey")),psk=wg_take(opts,"presharedkey");
    Json peer={{"publicKey",pub},{"allowedIPs",allowed},{"keepAlive",wg_number(wg_take(opts,"keepalive","0"),0,65535)}};
    if(!psk.empty())peer["preSharedKey"]=wg_key(psk);
    auto mtu=wg_number(wg_take(opts,"mtu","1420"),ipv6?1280:576,1500);
    p.wireguard={{"secretKey",wg_key(private_key)},{"address",addr},{"peers",Json::array({peer})},{"noKernelTun",true},{"mtu",mtu}};
    auto dns=wg_take(opts,"dns");if(!dns.empty())p.wireguard["remoteDNS"]=wg_ips(dns,8,false,false);
    auto reserved=wg_take(opts,"reserved");if(!reserved.empty()){
        auto values=wg_list(reserved,3);if(values.size()!=3)invalid();p.wireguard["reserved"]=Json::array();
        for(auto& v:values)p.wireguard["reserved"].push_back(wg_number(v,0,255));
    }
    if(!opts.empty())invalid();return p;
}
GatewayProfile wg_ini(std::string config){
    if(config.empty()||config.size()>2800||config.find('\0')!=std::string::npos)invalid();
    std::istringstream in(config);std::string line,section;std::map<std::string,std::string> iface,peer;
    unsigned interfaces=0,peers=0;
    while(std::getline(in,line)){
        auto hash=line.find('#');if(hash!=std::string::npos)line.resize(hash);line=trim(std::move(line));if(line.empty()||line.front()==';')continue;
        if(line=="[Interface]"){if(++interfaces!=1||peers)invalid();section="interface";continue;}
        if(line=="[Peer]"){if(++peers!=1||interfaces!=1)invalid();section="peer";continue;}
        auto eq=line.find('=');if(section.empty()||eq==std::string::npos)invalid();
        auto key=wg_lower(trim(line.substr(0,eq))),value=trim(line.substr(eq+1));auto& map=section=="interface"?iface:peer;
        if(key.empty()||value.empty()||!map.emplace(key,value).second)invalid();
    }
    if(interfaces!=1||peers!=1)invalid();
    auto private_key=wg_take(iface,"privatekey"),endpoint=wg_take(peer,"endpoint");
    std::map<std::string,std::string> opts;
    for(const char* name:{"address","dns","mtu","reserved"})if(iface.contains(name))opts[name]=wg_take(iface,name);
    for(const char* name:{"publickey","presharedkey","allowedips"})if(peer.contains(name))opts[name]=wg_take(peer,name);
    if(!opts.contains("allowedips"))invalid();
    if(peer.contains("persistentkeepalive"))opts["keepalive"]=wg_take(peer,"persistentkeepalive");
    if(!iface.empty()||!peer.empty())invalid();
    return wg_profile(std::move(endpoint),std::move(private_key),std::move(opts));
}

}
GatewayProfile GatewayProfile::parse(std::string input){
    input=trim(std::move(input));if(input=="direct")return {"direct"};
    if(input.starts_with("[Interface]"))return wg_ini(input);
    if(input.size()>4096)invalid();auto fragment=input.find('#');if(fragment!=std::string::npos)input.resize(fragment);
    if(input.starts_with("wireguard://profile/")||input.starts_with("wg://profile/"))return wg_ini(decode_b64(input.substr(input.find("/profile/")+9)));
    if(input.starts_with("vmess://")){
        Json j=Json::parse(decode_b64(input.substr(8)));if(!j.is_object())invalid();
        auto field=[&](const char* key,const std::string& fallback=std::string{}){auto it=j.find(key);if(it==j.end()||it->is_null())return fallback;if(it->is_string())return it->get<std::string>();if(it->is_number_integer())return it->dump();invalid();};
        if(field("v","2")!="2"||field("aid","0")!="0"||field("tls")!="tls")invalid();
        for(auto it=j.begin();it!=j.end();++it){const auto& k=it.key();if(k!="v"&&k!="ps"&&k!="add"&&k!="port"&&k!="id"&&k!="aid"&&k!="scy"&&k!="net"&&k!="type"&&k!="host"&&k!="path"&&k!="tls"&&k!="sni"&&k!="alpn"&&k!="fp")invalid();}
        auto cipher=field("scy","auto");if(cipher!="auto"&&cipher!="aes-128-gcm"&&cipher!="chacha20-poly1305")invalid();
        auto host=field("add"),uuid=field("id"),net=field("net","tcp"),header=field("type","none");
        if(!host_ok(host)||!uuid_ok(uuid)||(header!=""&&header!="none"&&!(net=="grpc"&&(header=="gun"||header=="multi"))))invalid();
        if(host.find(':')!=std::string::npos)host="["+host+"]";
        auto esc=[](const std::string& x){const char* hex="0123456789ABCDEF";std::string y;for(unsigned char c:x){if(std::isalnum(c)||c=='-'||c=='_'||c=='.'){y+=static_cast<char>(c);}else{y+='%';y+=hex[c>>4];y+=hex[c&15];}}return y;};
        auto uri="vless://"+uuid+"@"+host+":"+std::to_string(port_of(field("port")))+"?security=tls&type="+esc(net);
        auto add=[&](const char* name,const std::string& val){if(!val.empty())uri+="&"+std::string(name)+"="+esc(val);};
        add("sni",field("sni"));add("fp",field("fp"));add("alpn",field("alpn"));
        if(net=="grpc"){add("serviceName",field("path"));add("authority",field("host"));add("mode",header=="multi"?"multi":"gun");}
        else if(net=="ws"||net=="httpupgrade"||net=="xhttp"){add("host",field("host"));add("path",field("path"));}
        else if(!field("host").empty()||!field("path").empty())invalid();
        auto p=GatewayProfile::parse(uri);p.protocol="vmess";p.password=cipher;return p;
    }
    if(!bounded(input,4096))invalid();const auto split=input.find("://");if(split==std::string::npos)invalid();
    GatewayProfile p;p.protocol=input.substr(0,split);if(p.protocol=="socks5h"||p.protocol=="socks")p.protocol="socks5";if(p.protocol=="hy2")p.protocol="hysteria2";if(p.protocol=="wg")p.protocol="wireguard";if(p.protocol!="socks5"&&p.protocol!="http"&&p.protocol!="https"&&p.protocol!="vless"&&p.protocol!="trojan"&&p.protocol!="ss"&&p.protocol!="hysteria2"&&p.protocol!="wireguard"&&p.protocol!="tuic"&&p.protocol!="anytls"&&p.protocol!="socks4"&&p.protocol!="socks4a")invalid();
    auto authority=input.substr(split+3);auto hash=authority.find('#');if(hash!=std::string::npos)authority.resize(hash);
    std::map<std::string,std::string> opts;auto q=authority.find('?');
    if(q!=std::string::npos){auto tail=authority.substr(q+1);authority.resize(q);while(!tail.empty()){auto amp=tail.find('&');auto e=tail.substr(0,amp);auto eq=e.find('=');if(eq==std::string::npos||!opts.emplace(decode(e.substr(0,eq)),decode(e.substr(eq+1))).second)invalid();if(amp==std::string::npos)break;tail.erase(0,amp+1);}}
    if(p.protocol=="wireguard"){
        if(authority.ends_with("/"))authority.pop_back();auto at=authority.rfind('@');if(at==std::string::npos)invalid();
        auto key=decode(authority.substr(0,at));auto endpoint=authority.substr(at+1);std::map<std::string,std::string> normalized;
        for(auto& [k,v]:opts){auto name=wg_lower(k);if(name=="persistentkeepalive")name="keepalive";if(!normalized.emplace(std::move(name),v).second)invalid();}
        return wg_profile(std::move(endpoint),std::move(key),std::move(normalized));
    }
    if((p.protocol=="ss"||p.protocol=="hysteria2"||p.requires_singbox())&&authority.find('@')!=std::string::npos&&authority.ends_with("/"))authority.pop_back();
    const bool legacy_ss=p.protocol=="ss"&&authority.find('@')==std::string::npos;if(legacy_ss)authority=decode_b64(authority);
    if(p.protocol!="ss"&&authority.find('/')!=std::string::npos)invalid();
    auto at=authority.rfind('@');if(at!=std::string::npos){auto auth=authority.substr(0,at);authority.erase(0,at+1);if(p.protocol=="vless")p.user=decode(auth);else if(p.protocol=="trojan"||p.protocol=="hysteria2"||p.protocol=="anytls"){p.password=decode(auth);if(!bounded(p.password,255))invalid();}else if(p.protocol=="socks4"||p.protocol=="socks4a"){
        auto colon=auth.find(':');p.user=decode(auth.substr(0,colon));if(!p.user.empty()&&!bounded(p.user,255))invalid();if(colon!=std::string::npos&&colon+1<auth.size())invalid();
    }else {const bool encoded=p.protocol=="ss"&&auth.find(':')==std::string::npos;if(encoded)auth=decode_b64(decode(auth));auto colon=auth.find(':');if(colon==std::string::npos)invalid();p.user=(encoded||legacy_ss)?auth.substr(0,colon):decode(auth.substr(0,colon));p.password=(encoded||legacy_ss)?auth.substr(colon+1):decode(auth.substr(colon+1));if(!bounded(p.user,255)||!bounded(p.password,255))invalid();}}
    auto colon=authority.rfind(':');if(p.protocol=="hysteria2"&&(colon==std::string::npos||(authority.starts_with("[")&&authority.ends_with("]")))){authority+=":443";colon=authority.rfind(':');}if(colon==std::string::npos)invalid();
    p.host=authority.substr(0,colon);if(p.host.starts_with("[")&&p.host.ends_with("]"))p.host=p.host.substr(1,p.host.size()-2);else if(p.host.find(':')!=std::string::npos)invalid();
    if(!host_ok(p.host))invalid();p.port=port_of(authority.substr(colon+1));
    if(p.protocol=="vless"||p.protocol=="trojan"){
        auto take=[&](const std::string& key,const std::string& fallback=std::string{}){
            auto it=opts.find(key);if(it==opts.end())return fallback;auto value=std::move(it->second);opts.erase(it);return value;
        };
        if(p.protocol=="vless"){if(!uuid_ok(p.user)||take("encryption","none")!="none")invalid();}
        else if(!bounded(p.password,255))invalid();
        p.security=take("security",p.protocol=="trojan"?"tls":"");if(p.security!="tls"&&(p.security!="reality"||p.protocol!="vless"))invalid();
        p.transport=take("type","tcp");if(p.transport=="raw")p.transport="tcp";
        if(p.transport!="tcp"&&p.transport!="ws"&&p.transport!="grpc"&&p.transport!="xhttp"&&p.transport!="httpupgrade")invalid();
        p.sni=take("sni",p.host);if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos)invalid();
        p.flow=take("flow");if(!p.flow.empty()&&(p.protocol!="vless"||p.flow!="xtls-rprx-vision"||p.transport!="tcp"))invalid();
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
    }else if(p.protocol=="tuic"||p.protocol=="anytls"){
        if(!bounded(p.password,255)||(p.protocol=="tuic"&&!uuid_ok(p.user)))invalid();p.transport="singbox";p.security="tls";
        std::map<std::string,std::string> normalized;for(const auto& [k,v]:opts){auto key=wg_lower(k);std::replace(key.begin(),key.end(),'-','_');if(key=="allowinsecure"||key=="allow_insecure")key="insecure";if(!normalized.emplace(std::move(key),v).second)invalid();}
        auto take=[&](const std::string& key,const std::string& fallback=std::string{}){return wg_take(normalized,key,fallback);};
        p.sni=take("sni",p.host);if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos)invalid();
        auto insecure=take("insecure","0");if(insecure!="0"&&insecure!="false")invalid();
        Json tls={{"enabled",true},{"insecure",false},{"server_name",p.sni}};
        auto alpn=take("alpn",p.protocol=="tuic"?"h3":"");if(!alpn.empty()){
            auto items=wg_list(alpn,3);for(auto& token:items){if(token!="h3"&&token!="h2"&&token!="http/1.1")invalid();if(std::find(p.alpn.begin(),p.alpn.end(),token)!=p.alpn.end())invalid();p.alpn.push_back(token);}tls["alpn"]=p.alpn;
        }
        auto fp=take("fp");if(!fp.empty()){if(p.protocol!="anytls"||(fp!="chrome"&&fp!="firefox"&&fp!="edge"&&fp!="safari"&&fp!="ios"&&fp!="android"))invalid();p.fingerprint=fp;tls["utls"]={{"enabled",true},{"fingerprint",fp}};}
        p.singbox={{"type",p.protocol},{"password",p.password},{"tls",tls}};
        if(p.protocol=="tuic"){
            auto congestion=take("congestion_control","cubic"),relay=take("udp_relay_mode","native"),zero=take("zero_rtt_handshake","0");
            if((congestion!="bbr"&&congestion!="cubic"&&congestion!="new_reno")||(relay!="native"&&relay!="quic")||(zero!="0"&&zero!="false"))invalid();
            p.singbox["uuid"]=p.user;p.singbox["congestion_control"]=congestion;p.singbox["udp_relay_mode"]=relay;p.singbox["zero_rtt_handshake"]=false;
        }
        if(!normalized.empty())invalid();
    }else if(p.protocol=="socks4"||p.protocol=="socks4a"){
        if(!opts.empty()||!p.password.empty())invalid();p.transport="singbox";p.security="none";p.singbox={{"type","socks"},{"version",p.protocol=="socks4"?"4":"4a"},{"network","tcp"}};
        if(!p.user.empty())p.singbox["username"]=p.user;
    }else if(p.protocol=="hysteria2"){
        auto take=[&](const std::string& key,const std::string& fallback=std::string{}){auto it=opts.find(key);if(it==opts.end())return fallback;auto value=std::move(it->second);opts.erase(it);return value;};
        if(!bounded(p.password,255))invalid();p.security="tls";p.transport="hysteria";p.sni=take("sni",p.host);
        if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos)invalid();
        auto insecure=take("insecure","0");if(insecure!="0"&&insecure!="false")invalid();
        auto alpn=take("alpn","h3");if(alpn!="h3")invalid();p.alpn={"h3"};
        auto obfs=take("obfs"),secret=take("obfs-password");if(obfs=="salamander"){if(!bounded(secret,255))invalid();p.obfs_password=secret;}else if(!obfs.empty()||!secret.empty())invalid();
        if(!opts.empty())invalid();
    }else if(p.protocol=="https"){
        p.sni=p.host;
        if(auto it=opts.find("sni");it!=opts.end()){p.sni=it->second;opts.erase(it);}
        if(!host_ok(p.sni)||p.sni.find(':')!=std::string::npos||!opts.empty())invalid();
    }else if(p.protocol=="ss"){
        if(!opts.empty()||p.password.empty())invalid();
        if(p.user!="aes-128-gcm"&&p.user!="aes-256-gcm"&&p.user!="chacha20-ietf-poly1305"&&p.user!="xchacha20-ietf-poly1305")invalid();
    }else if(!opts.empty())invalid();
    return p;
}
bool GatewayProfile::requires_singbox()const{return protocol=="tuic"||protocol=="anytls"||protocol=="socks4"||protocol=="socks4a";}
bool GatewayProfile::singbox_tcp_only()const{return protocol=="socks4"||protocol=="socks4a";}
Json GatewayProfile::singbox_outbound(const std::string& tag)const{if(!requires_singbox()||!port||!host_ok(host)||!singbox.is_object())invalid();auto out=singbox;out["tag"]=tag;out["server"]=host;out["server_port"]=port;return out;}
Json GatewayProfile::outbound()const{
    if(requires_singbox())return {{"tag","selected"},{"protocol","sing-box-bridge-required"},{"settings",singbox_outbound("selected")}};
    if(protocol=="direct")return {{"tag","selected"},{"protocol","freedom"},{"settings",Json::object()}};
    if(protocol=="socks5"||protocol=="http"||protocol=="https"){Json server={{"address",host},{"port",port}};if(!user.empty()){server["user"]=user;server["pass"]=password;}Json out={{"tag","selected"},{"protocol",protocol=="socks5"?"socks":"http"},{"settings",server}};if(protocol=="https")out["streamSettings"]={{"security","tls"},{"tlsSettings",{{"serverName",sni},{"alpn",Json::array({"http/1.1"})}}}};return out;}
    if(protocol=="wireguard"){auto settings=wireguard;settings["peers"][0]["endpoint"]=(host.find(':')!=std::string::npos?"["+host+"]":host)+":"+std::to_string(port);return {{"tag","selected"},{"protocol","wireguard"},{"settings",settings}};}
    if(protocol=="hysteria2"){
        Json stream={{"network","hysteria"},{"security","tls"},{"tlsSettings",{{"serverName",sni},{"alpn",Json::array({"h3"})}}},{"hysteriaSettings",{{"version",2},{"auth",password},{"udpIdleTimeout",60}}}};
        if(!obfs_password.empty())stream["finalmask"]={{"udp",Json::array({Json{{"type","salamander"},{"settings",{{"password",obfs_password}}}}})}};
        return {{"tag","selected"},{"protocol","hysteria"},{"settings",{{"version",2},{"address",host},{"port",port}}},{"streamSettings",stream}};
    }
    if(protocol=="ss")return {{"tag","selected"},{"protocol","shadowsocks"},{"settings",{{"address",host},{"port",port},{"method",user},{"password",password}}}};
    if(protocol=="vless"||protocol=="trojan"||protocol=="vmess"){Json u={{"address",host},{"port",port}};if(protocol=="vless"){u["id"]=user;u["encryption"]="none";if(!flow.empty())u["flow"]=flow;}else if(protocol=="vmess"){u["id"]=user;u["security"]=password;}else u["password"]=password;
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
        return {{"tag","selected"},{"protocol",protocol},{"settings",u},{"streamSettings",stream}};
    }
    invalid();
}
std::string wireguard_ini_uri(std::string input){(void)wg_ini(input);return "wireguard://profile/"+wg_b64(input);}
Json gateway_config(const GatewayProfile& p,unsigned short port,const std::string& u,const std::string& pass,GatewayIngress ingress){
    if(p.requires_singbox())invalid();
    if(!port||!bounded(u,255)||!bounded(pass,255)||pass.size()<16)invalid();
    Json inbound={{"tag","local"},{"listen","127.0.0.1"},{"port",port},{"protocol","socks"},{"settings",{{"auth","password"},{"accounts",Json::array({Json{{"user",u},{"pass",pass}}})},{"udp",false}}}};
    if(ingress==GatewayIngress::http){inbound["protocol"]="http";inbound["settings"]={{"users",Json::array({Json{{"user",u},{"pass",pass}}})},{"allowTransparent",false}};}
    // An unmatched request is never sent directly. Only the explicitly chosen exit is selected.
    return {{"log",{{"loglevel","none"}}},{"inbounds",Json::array({inbound})},{"outbounds",Json::array({Json{{"tag","deny"},{"protocol","blackhole"}},p.outbound()})},{"routing",{{"domainStrategy","AsIs"},{"rules",Json::array({Json{{"type","field"},{"inboundTag",Json::array({"local"})},{"outboundTag","selected"}}})}}}};
}
Json gateway_pool_config(const std::vector<GatewayProfile>& profiles,unsigned short port,const std::string& user,const std::string& password){
    if(profiles.size()<2||profiles.size()>17)invalid();
    auto config=gateway_config(profiles.front(),port,user,password);auto& out=config["outbounds"];
    std::set<std::string> seen;
    for(std::size_t n=0;n<profiles.size();++n){
        const auto& p=profiles[n];if(p.protocol=="direct"||p.requires_singbox())invalid();
        auto entry=p.outbound();if(!seen.insert(entry.dump()).second)invalid();
        entry["tag"]=n==0?"pool-observed-primary":"pool-observed-reserve-"+std::to_string(n);
        if(n==0)out[1]=std::move(entry);else out.push_back(std::move(entry));
    }
    out.push_back(Json{{"tag","pool-reserve-loop"},{"protocol","loopback"},{"settings",{{"inboundTag","pool-reserve-in"}}}});
    config["routing"]["rules"]=Json::array({
        Json{{"type","field"},{"inboundTag",Json::array({"pool-reserve-in"})},{"balancerTag","pool-reserve"}},
        Json{{"type","field"},{"inboundTag",Json::array({"local"})},{"balancerTag","pool-primary"}}
    });
    config["routing"]["balancers"]=Json::array({
        Json{{"tag","pool-primary"},{"selector",Json::array({"pool-observed-primary"})},{"strategy",{{"type","leastPing"}}},{"fallbackTag","pool-reserve-loop"}},
        Json{{"tag","pool-reserve"},{"selector",Json::array({"pool-observed-reserve-"})},{"strategy",{{"type","leastPing"}}},{"fallbackTag","deny"}}
    });
    config["observatory"]={{"subjectSelector",Json::array({"pool-observed-"})},{"probeURL","https://www.gstatic.com/generate_204"},{"probeInterval","30s"},{"enableConcurrency",true}};
    return config;
}
std::size_t gateway_rotation_slot(std::uint64_t elapsed,unsigned interval,std::size_t count){
    if(!interval||count<2||count>17)invalid();
    return static_cast<std::size_t>((elapsed/interval)%count);
}
Json gateway_rotation_config(const std::vector<GatewayProfile>& profiles,const std::vector<unsigned short>& ports,const std::string& user,const std::string& password){
    if(profiles.size()<2||profiles.size()>17||ports.size()!=profiles.size())invalid();
    auto config=gateway_config(profiles.front(),ports.front(),user,password);auto& out=config["outbounds"];
    std::set<std::string> seen;std::set<unsigned short> used;Json in=Json::array(),rules=Json::array(),balancers=Json::array();
    for(std::size_t n=0;n<profiles.size();++n){
        const auto& p=profiles[n];if(p.protocol=="direct"||p.requires_singbox()||!ports[n]||!used.insert(ports[n]).second)invalid();
        auto entry=p.outbound();if(!seen.insert(entry.dump()).second)invalid();
        const auto index=std::to_string(n),tag="rotate-observed-"+index+"-end",incoming="rotate-local-"+index,balance="rotate-slot-"+index;
        entry["tag"]=tag;if(n==0)out[1]=std::move(entry);else out.push_back(std::move(entry));
        auto inbound=config["inbounds"][0];inbound["port"]=ports[n];inbound["tag"]=incoming;in.push_back(std::move(inbound));
        rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({incoming})},{"balancerTag",balance}});
        balancers.push_back(Json{{"tag",balance},{"selector",Json::array({tag})},{"strategy",{{"type","leastPing"}}},{"fallbackTag","rotate-fallback-loop"}});
    }
    out.push_back(Json{{"tag","rotate-fallback-loop"},{"protocol","loopback"},{"settings",{{"inboundTag","rotate-fallback-in"}}}});
    rules.push_back(Json{{"type","field"},{"inboundTag",Json::array({"rotate-fallback-in"})},{"balancerTag","rotate-fallback"}});
    balancers.push_back(Json{{"tag","rotate-fallback"},{"selector",Json::array({"rotate-observed-"})},{"strategy",{{"type","leastPing"}}},{"fallbackTag","deny"}});
    config["inbounds"]=std::move(in);config["routing"]["rules"]=std::move(rules);config["routing"]["balancers"]=std::move(balancers);
    config["observatory"]={{"subjectSelector",Json::array({"rotate-observed-"})},{"probeURL","https://www.gstatic.com/generate_204"},{"probeInterval","30s"},{"enableConcurrency",true}};
    return config;
}
Json gateway_score_config(const std::vector<GatewayProfile>& profiles,const std::vector<unsigned short>& slots,const std::vector<unsigned short>& probes,const std::string& user,const std::string& password){
    if(slots.size()!=profiles.size()||probes.size()!=profiles.size())invalid();
    auto config=gateway_rotation_config(profiles,slots,user,password);std::set<unsigned short> used(slots.begin(),slots.end());
    for(std::size_t n=0;n<probes.size();++n){
        if(!probes[n]||!used.insert(probes[n]).second)invalid();
        auto inbound=config["inbounds"][n];auto label="rating-probe-"+std::to_string(n);inbound["port"]=probes[n];inbound["tag"]=label;
        config["inbounds"].push_back(std::move(inbound));
        config["routing"]["rules"].push_back(Json{{"type","field"},{"inboundTag",Json::array({label})},{"outboundTag","rotate-observed-"+std::to_string(n)+"-end"}});
    }
    return config;
}
Json singbox_config(const std::vector<SingBoxEndpoint>& endpoints){
    if(endpoints.empty()||endpoints.size()>32)invalid();
    Json in=Json::array(),out=Json::array({Json{{"type","block"},{"tag","deny"}}}),rules=Json::array();std::set<unsigned short> used;
    for(std::size_t n=0;n<endpoints.size();++n){const auto& e=endpoints[n];if(!e.profile.requires_singbox()||!e.port||!used.insert(e.port).second||!bounded(e.user,255)||!bounded(e.password,255)||e.password.size()<16)invalid();
        auto incoming="local-"+std::to_string(n),outgoing="selected-"+std::to_string(n);
        in.push_back({{"type",e.ingress==GatewayIngress::http?"http":"socks"},{"tag",incoming},{"listen","127.0.0.1"},{"listen_port",e.port},{"users",Json::array({Json{{"username",e.user},{"password",e.password}}})}});
        out.push_back(e.profile.singbox_outbound(outgoing));
        if(e.profile.singbox_tcp_only())rules.push_back({{"inbound",Json::array({incoming})},{"network","udp"},{"action","reject"}});
        rules.push_back({{"inbound",Json::array({incoming})},{"action","route"},{"outbound",outgoing}});
    }
    return {{"log",{{"disabled",true}}},{"dns",{{"servers",Json::array({Json{{"type","local"},{"tag","local"}}})},{"final","local"}}},{"inbounds",in},{"outbounds",out},{"route",{{"rules",rules},{"final","deny"},{"default_domain_resolver","local"}}}};
}

}
