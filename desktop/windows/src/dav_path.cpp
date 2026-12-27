#include "contour/dav_path.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
bool safe_byte(unsigned char x){return x!=0&&x<0x7f?x>=32&&x!='/'&&x!='\\':x>=0x80;}
bool unreserved(unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~';}
int digit(unsigned char x){if(x>='0'&&x<='9')return x-'0';if(x>='a'&&x<='f')return x-'a'+10;if(x>='A'&&x<='F')return x-'A'+10;return -1;}
std::string decoded(std::string_view segment){
    std::string out;for(std::size_t i=0;i<segment.size();++i){
        unsigned char c=segment[i];if(c=='%'){if(segment.size()-i<3)throw std::invalid_argument("Неверная percent-ссылка");auto a=digit(segment[i+1]),b=digit(segment[i+2]);if(a<0||b<0)throw std::invalid_argument("Неверная percent-ссылка");c=static_cast<unsigned char>((a<<4)|b);i+=2;}
        if(!safe_byte(c))throw std::invalid_argument("Недопустимый сегмент WebDAV");
        out+=static_cast<char>(c);
    }
    if(out.empty()||out=="."||out==".."||out.size()>255)throw std::invalid_argument("Недопустимое имя WebDAV");return out;
}
std::string encoded(std::string_view name){
    if(name.empty()||name=="."||name==".."||name.size()>255)throw std::invalid_argument("Недопустимое имя WebDAV");
    static constexpr char digits[]="0123456789ABCDEF";std::string out;
    for(unsigned char c:name){if(!safe_byte(c))throw std::invalid_argument("Недопустимый символ WebDAV");if(unreserved(c))out+=static_cast<char>(c);else{out+='%';out+=digits[c>>4];out+=digits[c&15];}}return out;
}
bool display_utf8(std::string_view s){
    for(std::size_t i=0;i<s.size();){auto a=static_cast<unsigned char>(s[i++]);std::uint32_t c=a;unsigned n=0;
        if(a>=0x80){if(a>=0xc2&&a<=0xdf){c=a&31;n=1;}else if(a>=0xe0&&a<=0xef){c=a&15;n=2;}else if(a>=0xf0&&a<=0xf4){c=a&7;n=3;}else return false;
            if(n>s.size()-i)return false;for(unsigned j=0;j<n;++j){auto z=static_cast<unsigned char>(s[i++]);if((z&0xc0)!=0x80)return false;c=(c<<6)|(z&63);}
            if((n==2&&c<0x800)||(n==3&&c<0x10000)||c>0x10ffff||(c>=0xd800&&c<=0xdfff))return false;}
        if(c<32||(c>=0x7f&&c<=0x9f)||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069))return false;
    }return true;
}
}
std::string dav_path(std::string_view input,bool directory){
    if(input.empty()||input.front()!='/'||input.size()>4096||input.find_first_of("?#")!=std::string_view::npos)throw std::invalid_argument("Нужен абсолютный путь WebDAV без query/fragment");
    std::string out="/";std::size_t pos=1;
    while(pos<input.size()){
        auto slash=input.find('/',pos);if(slash==std::string_view::npos)slash=input.size();
        if(slash==pos)throw std::invalid_argument("Пустой сегмент WebDAV");
        if(out.size()>1)out+='/';out+=encoded(decoded(input.substr(pos,slash-pos)));pos=slash+1;
    }
    if(directory&&out!="/")out+='/';if(out.size()>4096)throw std::invalid_argument("Слишком длинный путь WebDAV");return out;
}
std::string dav_child(std::string_view directory,std::string_view name,bool child_directory){
    auto base=dav_path(directory,true);auto result=base+encoded(name)+(child_directory?"/":"");if(result.size()>4096)throw std::invalid_argument("Путь слишком длинный");return result;
}
bool dav_under_root(std::string_view root,std::string_view path){
    auto base=dav_path(root,true);auto child=dav_path(path,path.ends_with('/'));return child.starts_with(base)||(child.size()+1==base.size()&&base.starts_with(child)&&base.back()=='/');
}
std::string dav_parent(std::string_view root,std::string_view directory){
    auto base=dav_path(root,true),child=dav_path(directory,true);if(!child.starts_with(base))throw std::invalid_argument("Выход из выбранного WebDAV каталога");
    if(child==base)return base;child.pop_back();auto slash=child.find_last_of('/');return child.substr(0,slash+1);
}
std::string dav_display_name(std::string_view path){
    auto normalized=dav_path(path,path.ends_with('/'));if(normalized=="/")return "/";if(normalized.back()=='/')normalized.pop_back();
    auto i=normalized.find_last_of('/');auto segment=normalized.substr(i+1);auto name=decoded(segment);return display_utf8(name)?name:segment;
}
std::optional<std::string> dav_immediate_child(std::string_view directory,std::string_view href,bool is_directory){
    try{
        auto base=dav_path(directory,true),child=dav_path(href,is_directory);
        if(!child.starts_with(base)||child==base)return {};
        auto suffix=std::string_view(child).substr(base.size());if(suffix.ends_with('/'))suffix.remove_suffix(1);
        if(suffix.empty()||suffix.find('/')!=std::string_view::npos)return {};return child;
    }catch(...){return {};}
}
std::string dav_basic_token(std::string_view user,std::string_view password){
    if(user.size()>256||password.size()>4096||user.find(':')!=std::string_view::npos)throw std::invalid_argument("Некорректный логин WebDAV");
    auto control=[](unsigned char c){return c<32||c==127;};
    if(std::any_of(user.begin(),user.end(),control)||std::any_of(password.begin(),password.end(),control))throw std::invalid_argument("Управляющий символ в логине/пароле");
    static constexpr char base64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    // Do not assemble a plaintext user:password intermediate.
    auto size=user.size()+1+password.size();auto byte=[&](std::size_t i)->unsigned{if(i<user.size())return static_cast<unsigned char>(user[i]);if(i==user.size())return ':';return static_cast<unsigned char>(password[i-user.size()-1]);};
    std::string out;out.reserve((size+2)/3*4);
    for(std::size_t i=0;i<size;i+=3){auto a=byte(i),b=i+1<size?byte(i+1):0,c=i+2<size?byte(i+2):0;out+=base64[a>>2];out+=base64[((a&3)<<4)|(b>>4)];out+=i+1<size?base64[((b&15)<<2)|(c>>6)]:'=';out+=i+2<size?base64[c&63]:'=';}
    return out;
}
}
