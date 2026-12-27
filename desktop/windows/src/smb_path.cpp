#include "contour/smb_path.hpp"
#include "contour/device_links.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace contour {
namespace{
[[noreturn]] void invalid(){throw std::invalid_argument("SMB: недопустимый адрес, имя ресурса или путь");}
std::string upper(std::string_view s){std::string r(s);for(auto& c:r)if(c>='a'&&c<='z')c=static_cast<char>(c-32);return r;}
bool utf8_name(std::string_view s){
    for(std::size_t i=0;i<s.size();){
        auto c=static_cast<unsigned char>(s[i++]);unsigned code=c,n=0,min=0;
        if(c<0x80){if(c<32||c==127)return false;continue;}
        if(c>=0xc2&&c<=0xdf){code=c&31;n=1;min=0x80;}else if(c>=0xe0&&c<=0xef){code=c&15;n=2;min=0x800;}
        else if(c>=0xf0&&c<=0xf4){code=c&7;n=3;min=0x10000;}else return false;
        if(n>s.size()-i)return false;while(n--){auto b=static_cast<unsigned char>(s[i++]);if((b&0xc0)!=0x80)return false;code=(code<<6)|(b&63);}
        if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff)||(code>=0x80&&code<=0x9f)||(code>=0x202a&&code<=0x202e)||(code>=0x2066&&code<=0x2069))return false;
    }return true;
}
bool device_name(std::string_view s){
    auto dot=s.find('.');auto n=upper(s.substr(0,dot));if(n=="CON"||n=="PRN"||n=="AUX"||n=="NUL"||n=="CONIN$"||n=="CONOUT$")return true;
    return n.size()==4&&(n.starts_with("COM")||n.starts_with("LPT"))&&n.back()>='1'&&n.back()<='9';
}
}
std::string smb_component(std::string_view name){
    if(name.empty()||name.size()>255||name=="."||name==".."||name.back()=='.'||name.back()==' '||!utf8_name(name)||name.find_first_of("<>:\"/\\|?*")!=std::string_view::npos||device_name(name))invalid();
    return std::string(name);
}
SmbEndpoint smb_endpoint(std::string_view host,std::string_view port,std::string_view share,std::string_view domain,std::string_view user){
    if(!local_device_ipv4(host)||share.size()>80||domain.size()>128||user.empty()||user.size()>256||!utf8_name(domain)||!utf8_name(user)||user.find_first_of("/\\@")!=std::string_view::npos||domain.find_first_of("/\\@")!=std::string_view::npos)invalid();
    auto checked=smb_component(share);auto n=upper(checked);if(n=="ADMIN$"||n=="IPC$"||(n.size()==2&&n[0]>='A'&&n[0]<='Z'&&n[1]=='$'))invalid();
    unsigned p=445;if(!port.empty()){auto [end,ec]=std::from_chars(port.data(),port.data()+port.size(),p);if(ec!=std::errc{}||end!=port.data()+port.size()||!p||p>65535)invalid();}
    if(p!=445)invalid();
    return{std::string(host),std::move(checked),std::string(domain),std::string(user),static_cast<unsigned short>(p)};
}
std::vector<std::string> smb_path(std::string_view relative){
    if(relative.size()>4096)invalid();std::vector<std::string> out;while(!relative.empty()){
        auto slash=relative.find('/');auto part=relative.substr(0,slash);if(out.size()>=32)invalid();out.push_back(smb_component(part));
        if(slash==std::string_view::npos)break;relative.remove_prefix(slash+1);if(relative.empty())invalid();
    }return out;
}
std::string smb_join(const std::vector<std::string>& path){
    if(path.size()>32)invalid();std::string out;for(auto& segment:path){auto n=smb_component(segment);if(!out.empty())out+='/';out+=n;if(out.size()>4096)invalid();}return out;
}
}
