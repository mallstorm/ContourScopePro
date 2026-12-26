#include "contour/subscription.hpp"
#include <algorithm>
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
SubscriptionPlan parse_subscription(std::string text){
    if(text.size()>limit)throw std::invalid_argument("Подписка превышает 1 МБ");
    text=trim(strip_bom(std::move(text)));if(text.empty())throw std::invalid_argument("Подписка пуста");
    if(text.find("://")==std::string::npos)text=strip_bom(decode_base64(text));
    if(text.size()>limit)throw std::invalid_argument("Подписка превышает 1 МБ");
    SubscriptionPlan plan;std::unordered_set<std::string> seen;
    std::size_t pos=0,lines=0;
    while(pos<text.size()){
        auto end=text.find('\n',pos);if(end==std::string::npos)end=text.size();
        std::string line=trim(text.substr(pos,end-pos));pos=end+1;
        if(line.empty()||line[0]=='#')continue;
        if(++lines>max_lines)throw std::invalid_argument("Слишком много записей подписки");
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
}
