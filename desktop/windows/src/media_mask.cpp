#include "contour/media_mask.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
constexpr size_t max_candidates=32,max_length=4096;
[[noreturn]] void invalid(const char* reason){throw std::invalid_argument(reason);}
bool hex(unsigned char c){return (c>='0'&&c<='9')||(c>='A'&&c<='F')||(c>='a'&&c<='f');}
unsigned integer(std::string_view s){unsigned n=0;auto [p,e]=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||e!=std::errc{}||p!=s.data()+s.size()||n>1000000)invalid("Числовой диапазон: 0–1000000");return n;}
std::string encode(std::string_view s){
    if(s.size()>120)invalid("Вариант подстановки слишком длинный");std::string out;constexpr char h[]="0123456789ABCDEF";
    for(unsigned char c:s){if(c<32||c==127||c=='/'||c=='\\'||c=='?'||c=='#')invalid("Подстановка должна быть частью пути, без разделителей");
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=static_cast<char>(c);
        else{out+='%';out+=h[c>>4];out+=h[c&15];}}
    return out;
}
bool bad_path(std::string_view path){
    const auto q=path.find('?');path=path.substr(0,q);
    std::string lower(path);for(auto& c:lower)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
    if(lower.find("%2e")!=std::string::npos||lower.find("%2f")!=std::string::npos||lower.find("%5c")!=std::string::npos||lower.find("%00")!=std::string::npos)return true;
    size_t p=0;while(p<path.size()){auto e=path.find('/',p);auto piece=path.substr(p,e==std::string_view::npos?path.size()-p:e-p);if(piece=="."||piece=="..")return true;if(e==std::string_view::npos)break;p=e+1;}return false;
}
void append_options(std::vector<std::string>& values,std::vector<std::string> replacements){
    std::set<std::string> seen;std::erase_if(replacements,[&](const auto& v){return !seen.insert(v).second;});
    if(replacements.empty()||replacements.size()>max_candidates||values.size()>max_candidates/replacements.size())invalid("Слишком много вариантов: сузьте маску до 32 комбинаций");
    std::vector<std::string> next;next.reserve(values.size()*replacements.size());
    for(auto& prefix:values)for(auto& item:replacements){if(prefix.size()+item.size()>max_length)invalid("URL слишком длинный");next.push_back(prefix+item);}
    values=std::move(next);
}
std::vector<std::string> text_options(const std::vector<std::string>& source){
    if(source.size()>max_candidates)invalid("До 32 вариантов подстановки");std::vector<std::string> out;for(auto& value:source)out.push_back(encode(trim(value)));return out;
}
}
MediaMaskPlan parse_media_mask(std::string pattern,const MediaMaskOptions& options){
    pattern=trim(std::move(pattern));if(pattern.empty()||pattern.size()>2048||pattern.find('#')!=std::string::npos)invalid("Введите HTTP(S)-маску до 2048 байт без фрагмента");
    auto sep=pattern.find("://"),slash=sep==std::string::npos?std::string::npos:pattern.find('/',sep+3);
    if(slash==std::string::npos)invalid("Укажите HTTP(S) сервер и путь с маской");
    auto authority=pattern.substr(0,slash);
    if(authority.find_first_of("%{}()*?|@")!=std::string::npos||authority.find("xxx.xxx.xxx.xxx")!=std::string::npos||authority.find("yyyyy")!=std::string::npos)invalid("Адрес и порт сервера должны быть фиксированы");
    auto origin=Url::parse(authority+"/").origin();
    auto path=std::string_view(pattern).substr(slash);auto query=path.find('?');
    auto suffix=query==std::string_view::npos?std::string_view{}:path.substr(query);
    if(suffix.find("%d")!=std::string_view::npos||suffix.find("(.*)")!=std::string_view::npos||suffix.find("channel_name")!=std::string_view::npos||suffix.find('|')!=std::string_view::npos)invalid("Query-параметры не перебираются");
    path=path.substr(0,query);
    std::vector<std::string> candidates{origin};bool expanded=false;
    for(size_t i=0;i<path.size();){
        auto rest=path.substr(i);
        if(rest.starts_with("channel_name")){
            auto names=text_options(options.channel_names);append_options(candidates,std::move(names));i+=12;expanded=true;continue;
        }
        if(rest.starts_with("xxx.xxx.xxx.xxx")||rest.starts_with("yyyyy"))invalid("Для сетевых адресов используйте отдельный инструмент локальной сети");
        if(rest.front()=='('){
            auto e=rest.find(')');if(e==std::string_view::npos||e>512)invalid("Незакрытая группа вариантов");auto inner=rest.substr(1,e-1);std::vector<std::string> v;
            if(inner==".*")v=text_options(options.wildcards);
            else{if(inner.find('|')==std::string_view::npos)invalid("Используйте (вариант1|вариант2) или (.*)");size_t n=0;while(n<=inner.size()){auto z=inner.find('|',n);v.push_back(encode(inner.substr(n,z==std::string_view::npos?inner.size()-n:z-n)));if(z==std::string_view::npos)break;n=z+1;}}
            append_options(candidates,std::move(v));i+=e+1;expanded=true;continue;
        }
        if(rest.front()=='%'){
            unsigned width=0;size_t n=1;
            if(rest.size()>=4&&rest[1]=='0'&&rest[2]>='1'&&rest[2]<='6'&&rest[3]=='d'){width=rest[2]-'0';n=3;}
            bool numeric=n<rest.size()&&rest[n]=='d';
            // %d1 is an encoded byte, not a placeholder.
            if(n==1&&rest.size()>=3&&hex(rest[2]))numeric=false;
            if(numeric){++n;unsigned lo=options.first,hi=options.last;
                if(n<rest.size()&&rest[n]=='{'){auto e=rest.find('}',n+1);if(e==std::string_view::npos||e>32)invalid("Неверный диапазон %d{1-10}");auto range=rest.substr(n+1,e-n-1);auto dash=range.find('-');if(dash==std::string_view::npos)invalid("Диапазон должен иметь вид {1-10}");lo=integer(range.substr(0,dash));hi=integer(range.substr(dash+1));n=e+1;}
                if(lo>hi||hi>1000000||hi-lo+1>max_candidates)invalid("Диапазон должен содержать 1–32 числа");
                std::vector<std::string> v;for(unsigned number=lo;number<=hi;++number){auto value=std::to_string(number);if(value.size()<width)value.insert(0,width-value.size(),'0');v.push_back(std::move(value));}
                append_options(candidates,std::move(v));i+=n;expanded=true;continue;
            }
            if(rest.size()<3||!hex(rest[1])||!hex(rest[2]))invalid("Неверная подстановка или percent-код");
            for(auto& value:candidates)value.append(rest.substr(0,3));i+=3;continue;
        }
        unsigned char ch=rest.front();if(ch<=32||ch>=127||ch=='\\'||ch=='{'||ch=='}'||ch==')'||ch=='|'||ch=='*')invalid("Недопустимый символ в пути маски");
        for(auto& value:candidates)value.push_back(static_cast<char>(ch));++i;
    }
    if(!expanded)invalid("Добавьте хотя бы одну подстановку %d, (a|b), (.*) или channel_name");
    MediaMaskPlan result;result.origin=origin;std::set<std::string> seen;
    for(auto& value:candidates){value.append(suffix);if(bad_path(std::string_view(value).substr(origin.size())))invalid("Переходы между каталогами не допускаются");auto u=Url::parse(value);if(u.origin()!=origin)invalid("Выход за выбранный сервер запрещён");if(seen.insert(u.string()).second)result.candidates.push_back(std::move(u));}
    if(result.candidates.empty())invalid("Нет вариантов");return result;
}
bool channel_mask_matches(std::string_view pattern,std::string_view name){
    if(pattern.size()>256||name.size()>512)return false;
    auto decode=[](std::string_view value){
        std::vector<char32_t> out;
        for(size_t i=0;i<value.size();){unsigned char c=value[i++];char32_t cp=0;unsigned count=0;
            if(c<0x80)cp=c;else if(c>=0xC2&&c<=0xDF){cp=c&31;count=1;}else if(c>=0xE0&&c<=0xEF){cp=c&15;count=2;}else if(c>=0xF0&&c<=0xF4){cp=c&7;count=3;}else return std::vector<char32_t>{};
            if(i+count>value.size())return std::vector<char32_t>{};
            for(unsigned n=0;n<count;++n){unsigned char b=value[i++];if((b&0xC0)!=0x80)return std::vector<char32_t>{};cp=(cp<<6)|(b&63);}
            if((count==2&&cp<0x800)||(count==3&&cp<0x10000)||cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))return std::vector<char32_t>{};
            if((cp>=U'A'&&cp<=U'Z')||(cp>=U'А'&&cp<=U'Я'))cp+=32;else if(cp==U'Ё'||cp==U'ё')cp=U'е';else if(cp==U'І')cp=U'і';else if(cp==U'Ї')cp=U'ї';else if(cp==U'Є')cp=U'є';else if(cp==U'Ґ')cp=U'ґ';
            out.push_back(cp);
        }
        return out;
    };
    const auto p=decode(pattern),v=decode(name);if((p.empty()&&!pattern.empty())||(v.empty()&&!name.empty()))return false;
    size_t i=0,j=0,star=std::string_view::npos,back=0;
    while(j<v.size()){
        if(i<p.size()&&p[i]!=U'*'&&(p[i]==U'?'||p[i]==v[j])){++i;++j;}
        else if(i<p.size()&&p[i]==U'*'){star=i++;back=j;}
        else if(star!=std::string_view::npos){i=star+1;j=++back;}else return false;
    }
    while(i<p.size()&&p[i]==U'*')++i;return i==p.size();
}
}
