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
    std::cout<<"Subscription format and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
