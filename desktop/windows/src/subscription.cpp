#include "contour/subscription.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <unordered_set>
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
static SubscriptionPlan parse_list(std::string text,const std::string& protocol,bool source){
    if(text.size()>limit)throw std::invalid_argument("Подписка превышает 1 МБ");
    text=trim(strip_bom(std::move(text)));if(text.empty())throw std::invalid_argument("Подписка пуста");
    if(text.find("://")==std::string::npos&&protocol.empty())text=strip_bom(decode_base64(text));
    if(text.size()>limit)throw std::invalid_argument("Подписка превышает 1 МБ");
    SubscriptionPlan plan;std::unordered_set<std::string> seen;
    std::size_t pos=0,lines=0;
    while(pos<text.size()){
        auto end=text.find('\n',pos);if(end==std::string::npos)end=text.size();
        std::string line=trim(text.substr(pos,end-pos));pos=end+1;
        if(line.empty()||line[0]=='#')continue;
        if(++lines>max_lines){if(source){++plan.truncated;continue;}throw std::invalid_argument("Слишком много записей подписки");}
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
}
