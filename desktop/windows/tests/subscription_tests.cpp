#include "contour/subscription.hpp"
#include <iostream>
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <exception>
#include <stdexcept>
using namespace contour;
namespace {
void need(bool v,const char* why){if(!v)throw std::runtime_error(why);}
std::string encode(const std::string& s){
    constexpr char dict[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;unsigned acc=0,bits=0;
    for(unsigned char c:s){acc=(acc<<8)|c;bits+=8;while(bits>=6){bits-=6;out+=dict[(acc>>bits)&63];}}
    if(bits)out+=dict[(acc<<(6-bits))&63];while(out.size()%4)out+='=';return out;
}
}
int main(){try{
    const std::string vless="vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls";
    std::string raw="\xef\xbb\xbf# список\r\n";
    raw+="socks5://one:two@127.0.0.1:1080\r\n"+vless+"#Рабочий\r\n"+vless+"#duplicate\r\n"+vless+"#Ошибка импорта ключа\r\nnot a link\n";
    auto p=parse_subscription(raw);need(p.uris.size()==2&&p.duplicates==1&&p.invalid==2,"plain list");
    auto b64=encode(raw);auto encoded=parse_subscription(b64);need(encoded.uris==p.uris&&encoded.invalid==p.invalid,"base64");
    for(auto& c:b64){if(c=='+')c='-';if(c=='/')c='_';}while(!b64.empty()&&b64.back()=='=')b64.pop_back();
    auto urlsafe=parse_subscription(b64);need(urlsafe.uris==p.uris&&urlsafe.duplicates==1,"base64url");
    for(auto bad:{"","%%%","AAAA=A","A","YQ===","YR=="}){bool rejected=false;try{(void)parse_subscription(bad);}catch(...){rejected=true;}need(rejected,"malformed base64");}
    auto no=parse_subscription("https://example.com/sub\n"+vless+"#%D0%9E%D1%88%D0%B8%D0%B1%D0%BA%D0%B0%20%D0%B8%D0%BC%D0%BF%D0%BE%D1%80%D1%82%D0%B0%20%D0%BA%D0%BB%D1%8E%D1%87%D0%B0");need(no.uris.empty()&&no.invalid==2,"placeholder exclusion");
    auto bare=parse_source_list("8.8.8.8:8080\n8.8.8.8:8080\nhttp://1.1.1.1:3128\ninvalid\n","http");
    need(bare.uris.size()==2&&bare.duplicates==1&&bare.invalid==1,"registry bare list and dedup");
    need(parse_source_list(encode(vless),"").uris.size()==1,"registry mixed base64");
    std::string large;for(std::size_t i=0;i<source_list_entries+4;++i)large+="8.8.8.8:8080\n";
    auto limited=parse_source_list(large,"http");need(limited.uris.size()==1&&limited.truncated==4&&limited.duplicates==source_list_entries-1,"registry explicit truncation");
    // 30,000 owned/offline synthetic identifiers: parser only, no network requests.
    std::string batch1,batch2;for(int i=0;i<30000;++i){auto uri="127.0.0.1:"+std::to_string(10000+i)+"\n";(i<15000?batch1:batch2)+=uri;}
    auto parsed1=parse_source_list(batch1,"http"),parsed2=parse_source_list(batch2,"http");need(parsed1.uris.size()+parsed2.uris.size()==30000&&parsed1.truncated==0&&parsed2.truncated==0,"30k source parse capacity");
    bool user_limit=false;try{(void)parse_subscription(batch1);}catch(...){user_limit=true;}need(user_limit,"ordinary subscription limits not expanded");
    std::vector<std::size_t> native,modern;for(std::size_t i=0;i<30000;++i)(i%3?native:modern).push_back(i);
    std::vector<std::atomic_uint> visits(30000);std::atomic_size_t invoked{0};std::atomic_bool paused{true};SourceDispatchStats stats;std::exception_ptr dispatch_failure;
    std::jthread runner([&]{try{stats=dispatch_source_lanes(native,modern,8,2,[&]{return paused.load();},[](bool modern_lane,std::size_t slot){return slot<(modern_lane?1u:3u);},[&](std::size_t i,bool){++visits[i];++invoked;if(i<64)std::this_thread::sleep_for(std::chrono::milliseconds(2));});}catch(...){dispatch_failure=std::current_exception();}});
    std::this_thread::sleep_for(std::chrono::milliseconds(45));const bool pause_respected=invoked.load()==0;paused=false;runner.join();if(dispatch_failure)std::rethrow_exception(dispatch_failure);
    need(pause_respected&&stats.completed==30000&&invoked==30000&&!stats.cancelled&&stats.peak_native>0&&stats.peak_native<=3&&stats.peak_modern==1,"30k exactly-once bounded source scheduler and pause");
    need(std::all_of(visits.begin(),visits.end(),[](const auto& n){return n.load()==1;}),"source scheduler duplicate/missing candidate");
    std::stop_source cancel;invoked=0;auto stopped=dispatch_source_lanes(native,modern,8,2,{}, {},[&](std::size_t,bool){if(invoked.fetch_add(1)==99)cancel.request_stop();},cancel.get_token());
    need(stopped.cancelled&&stopped.completed>=100&&stopped.completed<=110,"bounded source cancellation");
    std::cout<<"PASS 30000 owned offline source candidate dispatch, actual lane ceilings, pause and cancellation; no network probes\n";
    for(auto host:{"127.0.0.1","10.1.2.3","172.16.0.2","192.168.1.2","169.254.1.1","100.64.0.1","198.18.1.1","192.0.2.1","203.0.113.1","198.51.100.1","224.0.0.1","255.255.255.255","0.1.2.3","001.1.1.1","1.2.3","1.2.3.4.5","::1","example.com","2130706433"})need(!public_source_ipv4(host),"nonpublic or ambiguous source address");
    need(public_source_ipv4("8.8.8.8")&&public_source_ipv4("1.1.1.1"),"public source literals");
    auto protocols=parse_source_list("https://example.com:443\ntrojan://fixture@example.com:443\nss://aes-128-gcm:fixture@example.com:443\nsocks5h://1.1.1.1:1080\nsocks5://1.1.1.1:1080\n","");
    need(protocols.uris.size()==4&&protocols.duplicates==1&&protocols.invalid==0,"expanded mixed source protocols");

    for(auto host:{"::1","::","::ffff:8.8.8.8","fc00::1","fe80::1","ff02::1","2001:db8::1","2001:0::1","2002::1","3fff::1","64:ff9b::808:808","2606:4700::1%3","2606:4700::1/64"})need(!public_source_ipv6(host),"nonpublic IPv6 rejection");
    need(public_source_ipv6("2606:4700:4700::1111")&&public_source_ipv6("2001:4860::8888"),"global IPv6");
    for(auto host:{"localhost","host.local","host.home.arpa","host.onion","host.i2p","host.invalid","10.1.3.4","1.2.3","bad..example.com","a-.example.com","example.com.","_host.example.com"})need(!public_source_hostname(host),"unsafe DNS names");
    need(public_source_hostname("server.example.com")&&public_source_hostname("a-b.example.net"),"FQDN eligible");
    need(choose_public_source_address({"2606:4700::1","1.1.1.1"})=="1.1.1.1","prefer IPv4 among verified global addresses");
    need(public_source_ipv6(choose_public_source_address({"2606:4700:0000::1"})),"IPv6 canonical selection");
    for(const auto& addresses:std::vector<std::vector<std::string>>{{},{"1.1.1.1","192.168.0.1"},{"2606:4700::1","::1"},{"127.0.0.1"}}){bool rejected=false;try{(void)choose_public_source_address(addresses);}catch(...){rejected=true;}need(rejected,"mixed or private DNS denied");}
    const std::string base="vless://12345678-1234-1234-1234-123456789abc@server.example.com:443?";
    std::vector<std::string> pin_cases={"socks5://me:p%40ss@server.example.com:1080","http://server.example.com:8080","https://server.example.com:443","ss://aes-128-gcm:p%40ss@server.example.com:8388","trojan://p%40ss@server.example.com:443",base+"security=tls&type=ws&path=%2Fchat",base+"security=tls&type=grpc&serviceName=chat&mode=multi",base+"security=tls&type=xhttp&mode=stream-up&path=%2Fchat&host=vhost.example.net",base+"security=reality&fp=chrome&pbk=9qnmoHhL3Y11QYT87kh2gG-wffp4nQBMjoY5sObegGw&sid=0123456789abcdef"};
    pin_cases.push_back("hy2://fixture%3Asecret@server.example.com:443?obfs=salamander&obfs-password=mask%40secret");
    pin_cases.push_back("vmess://"+encode(Json({{"v","2"},{"add","server.example.com"},{"port",443},{"id","12345678-1234-1234-1234-123456789abc"},{"aid","0"},{"scy","auto"},{"net","ws"},{"type","none"},{"path","/test"},{"tls","tls"}}).dump()));
    for(const auto& raw:pin_cases)for(const auto& literal:std::vector<std::string>{"1.1.1.1","2606:4700::1"}){
        auto original=GatewayProfile::parse(raw);auto pinned=GatewayProfile::parse(pinned_source_uri(original,literal));
        need(pinned.host==choose_public_source_address({literal}),"pinned public address");
        need(pinned.protocol==original.protocol&&pinned.sni==original.sni&&pinned.user==original.user&&pinned.password==original.password,"preserve authentication and SNI");
        if(original.protocol=="hysteria2")need(pinned.obfs_password==original.obfs_password&&pinned.outbound()["streamSettings"]["hysteriaSettings"]["auth"]==original.password,"HY2 pin preserves authentication and obfs");
        if(original.transport=="ws"&&original.transport_host.empty())need(pinned.transport_host==original.host,"preserve implicit WS authority");
    }
    const std::string config="# fixture\n[Interface]\nPrivateKey = mP+o4jHWOAtKB6sXJe8NY0EUCVSBrhFWkVgm8fKCtlA=\nAddress = 10.66.0.2/32\nDNS = 1.1.1.1\n[Peer]\nPublicKey = EMHSWpFPwmvg6Th869cJZKKVH5Wy9Nb3FWXECBQDZBA=\nAllowedIPs = 0.0.0.0/0\nEndpoint = server.example.com:51820\n";
    auto plan=parse_subscription(config);need(plan.uris.size()==1,"raw WireGuard INI subscription");
    auto b64plan=parse_subscription(encode(config));need(b64plan.uris.size()==1,"Base64 WireGuard INI");
    auto wg=GatewayProfile::parse(plan.uris[0]);auto wg_pinned=GatewayProfile::parse(pinned_source_uri(wg,"1.1.1.1"));
    need(wg_pinned.protocol=="wireguard"&&wg_pinned.host=="1.1.1.1"&&wg_pinned.wireguard==wg.wireguard,"WireGuard source pin preserves all peer parameters");
    bool rejected=false;try{(void)pinned_source_uri(GatewayProfile::parse(pin_cases[0]),"127.0.0.1");}catch(...){rejected=true;}need(rejected,"no private pinned URI");
    std::cout<<"Subscription format and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
