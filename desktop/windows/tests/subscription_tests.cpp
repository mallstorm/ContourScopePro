#include "contour/subscription.hpp"
#include <iostream>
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
    std::string large;for(int i=0;i<4100;++i)large+="8.8.8.8:8080\n";
    auto limited=parse_source_list(large,"http");need(limited.uris.size()==1&&limited.truncated==4&&limited.duplicates==4095,"registry explicit truncation");
    for(auto host:{"127.0.0.1","10.1.2.3","172.16.0.2","192.168.1.2","169.254.1.1","100.64.0.1","198.18.1.1","192.0.2.1","203.0.113.1","198.51.100.1","224.0.0.1","255.255.255.255","0.1.2.3","001.1.1.1","1.2.3","1.2.3.4.5","::1","example.com","2130706433"})need(!public_source_ipv4(host),"nonpublic or ambiguous source address");
    need(public_source_ipv4("8.8.8.8")&&public_source_ipv4("1.1.1.1"),"public source literals");
    auto protocols=parse_source_list("https://example.com:443\ntrojan://fixture@example.com:443\nss://aes-128-gcm:fixture@example.com:443\nsocks5h://1.1.1.1:1080\nsocks5://1.1.1.1:1080\n","");
    need(protocols.uris.size()==4&&protocols.duplicates==1&&protocols.invalid==0,"expanded mixed source protocols");
    std::cout<<"Subscription format and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
