#include "contour/ssh_safety.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
bool utf8_char(std::string_view b,std::size_t& i,std::uint32_t& c){
    auto start=i;auto x=static_cast<unsigned char>(b[i++]);c=x;unsigned n=0;
    if(x>=0x80){
        if(x>=0xc2&&x<=0xdf){c=x&31;n=1;}else if(x>=0xe0&&x<=0xef){c=x&15;n=2;}else if(x>=0xf0&&x<=0xf4){c=x&7;n=3;}else{i=start+1;return false;}
        if(n>b.size()-i){i=start+1;return false;}
        for(unsigned j=0;j<n;++j){auto v=static_cast<unsigned char>(b[i++]);if((v&192)!=128){i=start+1;return false;}c=(c<<6)|(v&63);}
        if((n==2&&c<0x800)||(n==3&&c<0x10000)||c>0x10ffff||(c>=0xd800&&c<=0xdfff)){i=start+1;return false;}
    }
    return true;
}
bool invisible(std::uint32_t c){return c<32||(c>=127&&c<=159)||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069)||c==0xfeff;}
void escaped(std::string& out,unsigned char c){static constexpr char hex[]="0123456789ABCDEF";out+="\\x";out+=hex[c>>4];out+=hex[c&15];}
}
std::string ssh_fingerprint(std::span<const std::uint8_t> bytes){
    if(bytes.size()!=32)throw std::invalid_argument("SSH: требуется SHA-256");
    std::string out="SHA256:";out.reserve(50);
    for(std::size_t i=0;i<bytes.size();i+=3){
        unsigned a=bytes[i],b=i+1<bytes.size()?bytes[i+1]:0,c=i+2<bytes.size()?bytes[i+2]:0;
        out+=alphabet[a>>2];out+=alphabet[((a&3)<<4)|(b>>4)];
        if(i+1<bytes.size())out+=alphabet[((b&15)<<2)|(c>>6)];
        if(i+2<bytes.size())out+=alphabet[c&63];
    }return out;
}
bool ssh_pin_valid(std::string_view pin){
    if(pin.size()!=50||!pin.starts_with("SHA256:"))return false;
    auto b=pin.substr(7);if(std::any_of(b.begin(),b.end(),[](char x){return alphabet.find(x)==std::string_view::npos;}))return false;
    return alphabet.find(b.back())%4==0;
}
bool ssh_pin_matches(std::string_view expected,std::string_view actual){
    if(!ssh_pin_valid(expected)||!ssh_pin_valid(actual))return false;
    unsigned diff=0;for(std::size_t i=0;i<expected.size();++i)diff|=static_cast<unsigned char>(expected[i]^actual[i]);return diff==0;
}
bool ssh_safe_name(std::string_view s){
    if(s.empty()||s.size()>255||s=="."||s==".."||s.find_first_of("/\\")!=std::string_view::npos)return false;
    for(std::size_t i=0;i<s.size();){std::uint32_t c=0;if(!utf8_char(s,i,c)||invisible(c))return false;}
    return true;
}
std::string ssh_path(std::string_view input){
    if(input.empty()||input.front()!='/'||input.size()>4096)throw std::invalid_argument("SSH/SFTP: нужен абсолютный путь");
    if(input=="/")return "/";
    std::string result;std::size_t pos=1;
    while(pos<input.size()){
        auto end=input.find('/',pos);if(end==std::string_view::npos)end=input.size();auto part=input.substr(pos,end-pos);
        if(!ssh_safe_name(part))throw std::invalid_argument("SSH/SFTP: небезопасный сегмент пути");
        result+='/';result.append(part);pos=end+1;
    }return result.empty()?"/":result;
}
std::string ssh_child(std::string_view dir,std::string_view name){auto root=ssh_path(dir);if(!ssh_safe_name(name))throw std::invalid_argument("SSH/SFTP: недопустимое имя");auto next=(root=="/"?root:root+"/")+std::string(name);return ssh_path(next);}
bool ssh_under_root(std::string_view root,std::string_view path){auto a=ssh_path(root),b=ssh_path(path);return a=="/"||b==a||(b.size()>a.size()&&b.starts_with(a)&&b[a.size()]=='/');}
std::string ssh_parent(std::string_view root,std::string_view path){
    auto a=ssh_path(root),b=ssh_path(path);if(!ssh_under_root(a,b))throw std::invalid_argument("SSH/SFTP: вне выбранного корня");if(a==b)return a;auto pos=b.find_last_of('/');return pos?b.substr(0,pos):"/";
}
std::string ssh_display_text(std::string_view text,std::size_t limit){
    std::string out;out.reserve(std::min(text.size(),limit));
    for(std::size_t i=0;i<text.size();){std::size_t start=i;std::uint32_t c=0;bool good=utf8_char(text,i,c);
        if(good&&(!invisible(c)||c=='\n'||c=='\r'||c=='\t')){if(i-start>limit-out.size())break;out.append(text.substr(start,i-start));}
        else{if((i-start)*4>limit-out.size())break;for(auto v:text.substr(start,i-start))escaped(out,static_cast<unsigned char>(v));}
        if(out.size()==limit)break;
    }return out;
}
}
