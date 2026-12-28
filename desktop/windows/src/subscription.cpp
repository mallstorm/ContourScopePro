#include "contour/subscription.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <stdexcept>
#include <unordered_set>
#include <thread>
#include <atomic>
#include <mutex>
#include <exception>
#include <chrono>
namespace contour {
namespace {
constexpr std::size_t limit=1024*1024, max_lines=4096;
int b64(unsigned char c){
    if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;
    if(c>='0'&&c<='9')return c-'0'+52;if(c=='+'||c=='-')return 62;if(c=='/'||c=='_')return 63;return -1;
}
std::string decode_base64(const std::string& input){
    std::string chars;chars.reserve(input.size());for(unsigned char c:input)if(c!=' '&&c!='\r'&&c!='\n'&&c!='\t')chars+=char(c);
    unsigned pad=0;while(!chars.empty()&&chars.back()=='='){chars.pop_back();++pad;}
    if(chars.empty()||pad>2||chars.size()%4==1||(pad&&((chars.size()+pad)%4!=0)))throw std::invalid_argument("Неверный формат подписки Base64");
    unsigned bits=0,acc=0;std::string decoded;decoded.reserve(chars.size()/4*3);
    for(unsigned char c:chars){int n=b64(c);if(n<0)throw std::invalid_argument("Неверный формат подписки Base64");acc=(acc<<6)|static_cast<unsigned>(n);bits+=6;if(bits>=8){bits-=8;decoded.push_back(static_cast<char>((acc>>bits)&255));}}
    if(bits&&(acc&((1u<<bits)-1)))throw std::invalid_argument("Неверный формат подписки Base64");
    return decoded;
}
std::string strip_bom(std::string s){if(s.starts_with("\xef\xbb\xbf"))s.erase(0,3);return s;}
}
static bool is_wg_ini(std::string_view text){
    while(!text.empty()){auto end=text.find('\n');auto line=trim(std::string(text.substr(0,end)));if(end==std::string_view::npos)text={};else text.remove_prefix(end+1);if(line.empty()||line[0]=='#'||line[0]==';')continue;return line=="[Interface]";}return false;
}
static SubscriptionPlan parse_list(std::string text,const std::string& protocol,bool source){
    if(text.size()>(source?source_list_bytes:limit))throw std::invalid_argument(source?"Список источника превышает 4 МБ":"Подписка превышает 1 МБ");
    text=trim(strip_bom(std::move(text)));if(text.empty())throw std::invalid_argument("Подписка пуста");
    if(protocol.empty()&&is_wg_ini(text))text=wireguard_ini_uri(std::move(text));
    else if(text.find("://")==std::string::npos&&protocol.empty()){text=trim(strip_bom(decode_base64(text)));if(is_wg_ini(text))text=wireguard_ini_uri(std::move(text));}
    if(text.size()>(source?source_list_bytes:limit))throw std::invalid_argument(source?"Список источника превышает 4 МБ":"Подписка превышает 1 МБ");
    SubscriptionPlan plan;std::unordered_set<std::string> seen;
    std::size_t pos=0,lines=0;
    while(pos<text.size()){
        auto end=text.find('\n',pos);if(end==std::string::npos)end=text.size();
        std::string line=trim(text.substr(pos,end-pos));pos=end+1;
        if(line.empty()||line[0]=='#')continue;
        if(++lines>(source?source_list_entries:max_lines)){if(source){++plan.truncated;continue;}throw std::invalid_argument("Слишком много записей подписки");}
        if(!protocol.empty()&&line.find("://")==std::string::npos)line=protocol+"://"+line;
        try{
            auto profile=GatewayProfile::parse(line);if(profile.protocol=="direct")throw std::invalid_argument("direct");
            // Ignore a provider's error placeholder even if disguised as a syntactically valid VLESS link.
            auto hash=line.find('#');if(hash!=std::string::npos){
                auto label=line.substr(hash+1);
                std::string decoded;for(std::size_t i=0;i<label.size();i++){if(label[i]=='%'&&i+2<label.size()){
                    auto hex=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;};
                    int a=hex(label[i+1]),b=hex(label[i+2]);if(a>=0&&b>=0){decoded+=static_cast<char>(16*a+b);i+=2;continue;}}
                    decoded+=label[i]=='+'?' ':label[i];}
                if(decoded.find("ОШИБКА_ИМПОРТА_КЛЮЧА")!=std::string::npos||decoded.find("Ошибка импорта ключа")!=std::string::npos||decoded.find("Ошибка_импорта_ключа")!=std::string::npos)throw std::invalid_argument("placeholder");
            }
            if(!seen.insert(profile.outbound().dump()).second){++plan.duplicates;continue;}
            plan.uris.push_back(std::move(line));
        }catch(const std::exception&){++plan.invalid;}
    }
    if(!lines)throw std::invalid_argument("В подписке нет записей");
    return plan;
}
SubscriptionPlan parse_subscription(std::string text){return parse_list(std::move(text),"",false);}
SubscriptionPlan parse_source_list(std::string text,const std::string& protocol){return parse_list(std::move(text),protocol,true);}
SourceDispatchStats dispatch_source_lanes(const std::vector<std::size_t>& native,const std::vector<std::size_t>& modern,
    std::size_t native_budget,std::size_t modern_budget,const std::function<bool()>& paused,
    const std::function<bool(bool,std::size_t)>& allowed,const std::function<void(std::size_t,bool)>& work,std::stop_token stop){
    if(!native_budget||native_budget>16||!modern_budget||modern_budget>4||native.size()+modern.size()>source_total_entries||!work)throw std::invalid_argument("Source dispatch limits");
    std::atomic_size_t done{0},next_native{0},next_modern{0},active_native{0},active_modern{0},peak_native{0},peak_modern{0};
    std::atomic_bool failed=false;std::mutex exception_mutex;std::exception_ptr failure;
    auto worker=[&](std::stop_token own,const std::vector<std::size_t>& lane,std::atomic_size_t& next,std::atomic_size_t& active,std::atomic_size_t& peak,bool is_modern,std::size_t slot){
        auto stopped=[&]{return stop.stop_requested()||own.stop_requested()||failed.load();};
        try{while(!stopped()){
            while(!stopped()&&next.load()<lane.size()&&((paused&&paused())||(allowed&&!allowed(is_modern,slot))))std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if(stopped()||next.load()>=lane.size())break;auto position=next.fetch_add(1);if(position>=lane.size())break;
            const auto in_flight=active.fetch_add(1)+1;auto previous=peak.load();while(in_flight>previous&&!peak.compare_exchange_weak(previous,in_flight)){}
            try{work(lane[position],is_modern);++done;}catch(...){--active;throw;}--active;
        }}catch(...){std::lock_guard lock(exception_mutex);if(!failure)failure=std::current_exception();failed=true;}
    };
    std::vector<std::jthread> workers;
    try{for(std::size_t n=0;n<std::min(native_budget,native.size());++n)workers.emplace_back([&,n](std::stop_token own){worker(own,native,next_native,active_native,peak_native,false,n);});
        for(std::size_t n=0;n<std::min(modern_budget,modern.size());++n)workers.emplace_back([&,n](std::stop_token own){worker(own,modern,next_modern,active_modern,peak_modern,true,n);});
    }catch(...){failed=true;for(auto& t:workers)t.request_stop();for(auto& t:workers)t.join();throw;}
    for(auto& t:workers)t.join();if(failure)std::rethrow_exception(failure);
    return {done.load(),peak_native.load(),peak_modern.load(),stop.stop_requested()};
}
bool public_source_ipv4(const std::string& host){
    std::array<unsigned,4> oct{};std::size_t begin=0;
    for(std::size_t i=0;i<4;++i){
        auto end=host.find('.',begin);
        if(i==3){if(end!=std::string::npos)return false;end=host.size();}
        else if(end==std::string::npos)return false;
        if(end<=begin||end-begin>3||(end-begin>1&&host[begin]=='0'))return false;
        auto r=std::from_chars(host.data()+begin,host.data()+end,oct[i]);
        if(r.ec!=std::errc{}||r.ptr!=host.data()+end||oct[i]>255)return false;
        begin=end+1;
    }
    auto a=oct[0],b=oct[1],c=oct[2];
    // Reject special-purpose, private, CGNAT, loopback, link-local, documentation and multicast/reserved blocks.
    if(a==0||a==10||a==127||a>=224||(a==100&&b>=64&&b<=127)||(a==169&&b==254)||(a==172&&b>=16&&b<=31)||(a==192&&(b==168||b==0||b==88))||(a==198&&(b==18||b==19||(b==51&&c==100)))||(a==203&&b==0&&c==113))return false;
    return true;
}
bool public_source_ipv6(const std::string& host){
    if(host.find(':')==std::string::npos||host.find_first_of("/%[]")!=std::string::npos)return false;
    try{
        auto a=Subnet6::parse(host+"/128").address;
        // Global unicast only. Reject IETF protocol assignments, documentation, 6to4 and new documentation block.
        if((a[0]&0xe0)!=0x20)return false;
        if(a[0]==0x20&&a[1]==0x01&&(a[2]<2||(a[2]==0x0d&&a[3]==0xb8)))return false;
        if(a[0]==0x20&&a[1]==0x02)return false;
        if(a[0]==0x3f&&a[1]==0xff&&(a[2]&0xf0)==0)return false;
        return true;
    }catch(...){return false;}
}
bool public_source_hostname(const std::string& host){
    if(host.empty()||host.size()>253||host.find('.')==std::string::npos||host.ends_with("."))return false;
    std::string lower;lower.reserve(host.size());
    for(unsigned char c:host){if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.'))return false;lower+=static_cast<char>(std::tolower(c));}
    std::size_t start=0,last=0;
    while(start<lower.size()){
        auto end=lower.find('.',start);if(end==std::string::npos)end=lower.size();
        if(end==start||end-start>63||lower[start]=='-'||lower[end-1]=='-')return false;
        last=start;start=end+1;
    }
    if(lower[last]<'a'||lower[last]>'z')return false; // reject ambiguous numeric aliases
    for(const std::string suffix:{".localhost",".local",".internal",".home.arpa",".onion",".i2p",".test",".example",".invalid",".lan",".arpa"})if(lower.ends_with(suffix))return false;
    return true;
}
std::string choose_public_source_address(const std::vector<std::string>& addresses){
    if(addresses.empty()||addresses.size()>64)throw std::invalid_argument("DNS: нет допустимых адресов");
    std::string ipv4,ipv6;
    for(const auto& host:addresses){
        if(public_source_ipv4(host)){if(ipv4.empty())ipv4=host;}
        else if(public_source_ipv6(host)){if(ipv6.empty())ipv6=Subnet6::text(Subnet6::parse(host+"/128").address);}
        else throw std::invalid_argument("Исключён непубличный или специальный адрес");
    }
    return ipv4.empty()?ipv6:ipv4;
}

std::string pinned_source_uri(GatewayProfile p,const std::string& literal){
    const auto safe=choose_public_source_address({literal});
    if(p.protocol=="direct")throw std::invalid_argument("Не является сервером");
    const auto original=p.host;
    if(original!=safe&&public_source_hostname(original)&&p.transport_host.empty()){
        if(p.transport=="ws"||p.transport=="httpupgrade"||p.transport=="xhttp")p.transport_host=original;
        // gRPC falls back to the TLS server name if no authority is provided; sni is preserved below.
    }
    p.host=safe;
    auto esc=[](const std::string& value){
        constexpr char hex[]="0123456789ABCDEF";std::string out;
        for(unsigned char c:value){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=static_cast<char>(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}
        return out;
    };
    auto b64encode=[](const std::string& value){
        constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;unsigned acc=0,bits=0;for(unsigned char c:value){acc=(acc<<8)|c;bits+=8;while(bits>=6){bits-=6;out+=alphabet[(acc>>bits)&63];}}
        if(bits)out+=alphabet[(acc<<(6-bits))&63];while(out.size()%4)out+='=';return out;
    };
    std::string alpn;for(auto& name:p.alpn){if(!alpn.empty())alpn+=",";alpn+=name;}
    std::string uri;
    if(p.protocol=="wireguard"){
        auto join=[](const Json& values){std::string out;for(const auto& item:values){if(!out.empty())out+=",";out+=item.is_string()?item.get<std::string>():item.dump();}return out;};
        const auto& device=p.wireguard;const auto& peer=device.at("peers")[0];
        std::string ini="[Interface]\nPrivateKey = "+device.at("secretKey").get<std::string>()+"\nAddress = "+join(device.at("address"))+"\nMTU = "+device.at("mtu").dump()+"\n";
        if(device.contains("remoteDNS"))ini+="DNS = "+join(device.at("remoteDNS"))+"\n";
        if(device.contains("reserved"))ini+="Reserved = "+join(device.at("reserved"))+"\n";
        ini+="[Peer]\nPublicKey = "+peer.at("publicKey").get<std::string>()+"\nAllowedIPs = "+join(peer.at("allowedIPs"))+"\nPersistentKeepalive = "+peer.at("keepAlive").dump()+"\nEndpoint = "+(p.host.find(':')!=std::string::npos?"["+p.host+"]":p.host)+":"+std::to_string(p.port)+"\n";
        if(peer.contains("preSharedKey"))ini+="PresharedKey = "+peer.at("preSharedKey").get<std::string>()+"\n";
        uri=wireguard_ini_uri(std::move(ini));
    }else if(p.protocol=="vmess"){
        Json j={{"v","2"},{"add",p.host},{"port",p.port},{"id",p.user},{"aid","0"},{"scy",p.password},{"net",p.transport},{"type",p.transport=="grpc"?p.mode:"none"},{"tls","tls"},{"sni",p.sni}};
        if(!p.fingerprint.empty())j["fp"]=p.fingerprint;if(!alpn.empty())j["alpn"]=alpn;
        if(p.transport=="grpc"){j["host"]=p.transport_host;j["path"]=p.service;}
        else if(p.transport!="tcp"){j["host"]=p.transport_host;j["path"]=p.transport_path;}
        uri="vmess://"+b64encode(j.dump());
    }else{
        uri=p.protocol+"://";
        if(p.protocol=="vless")uri+=esc(p.user)+"@";
        else if(p.protocol=="trojan"||p.protocol=="hysteria2"||p.protocol=="anytls")uri+=esc(p.password)+"@";
        else if(!p.user.empty())uri+=esc(p.user)+":"+esc(p.password)+"@";
        uri+=(p.host.find(':')!=std::string::npos?"["+p.host+"]":p.host)+":"+std::to_string(p.port);
        bool first=true;auto add=[&](const char* key,const std::string& value){uri+=first?"?":"&";first=false;uri+=std::string(key)+"="+esc(value);};
        if(p.protocol=="https")add("sni",p.sni);
        if(p.protocol=="hysteria2"){add("sni",p.sni);if(!p.obfs_password.empty()){add("obfs","salamander");add("obfs-password",p.obfs_password);}}
        if(p.protocol=="tuic"||p.protocol=="anytls"){add("sni",p.sni);if(!alpn.empty())add("alpn",alpn);if(!p.fingerprint.empty())add("fp",p.fingerprint);if(p.protocol=="tuic"){add("congestion_control",p.singbox.at("congestion_control").get<std::string>());add("udp_relay_mode",p.singbox.at("udp_relay_mode").get<std::string>());}}
        if(p.protocol=="vless"||p.protocol=="trojan"){
            add("security",p.security);add("type",p.transport);add("sni",p.sni);
            if(!p.flow.empty())add("flow",p.flow);if(!p.fingerprint.empty())add("fp",p.fingerprint);
            if(p.security=="reality"){add("pbk",p.server_key);add("sid",p.short_id);add("spx",p.spider_path);}
            else if(!alpn.empty())add("alpn",alpn);
            if(p.transport=="grpc"){add("serviceName",p.service);add("mode",p.mode);if(!p.transport_host.empty())add("authority",p.transport_host);}
            else if(p.transport!="tcp"){add("path",p.transport_path);if(!p.transport_host.empty())add("host",p.transport_host);if(p.transport=="xhttp")add("mode",p.mode);}
        }
    }
    // Reject any serialization that changes parameters or introduces unsupported syntax.
    if(GatewayProfile::parse(uri).outbound()!=p.outbound())throw std::invalid_argument("Не удалось безопасно закрепить адрес сервера");
    return uri;
}

}
