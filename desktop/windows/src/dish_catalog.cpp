#include "contour/dish_catalog.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::size_t cap=8*1024*1024,rows_cap=100000;
[[noreturn]] void malformed(){throw std::invalid_argument("DVB: неверный или слишком большой каталог");}
std::string_view trim(std::string_view v){while(!v.empty()&&(v.front()==' '||v.front()=='\t'||v.front()=='\r'))v.remove_prefix(1);while(!v.empty()&&(v.back()==' '||v.back()=='\t'||v.back()=='\r'))v.remove_suffix(1);return v;}
template<class T>T numeric(std::string_view v,int base=10){v=trim(v);T n{};auto [p,e]=std::from_chars(v.data(),v.data()+v.size(),n,base);if(v.empty()||e!=std::errc{}||p!=v.data()+v.size())malformed();return n;}
double decimal(std::string_view v){std::string s(trim(v));std::replace(s.begin(),s.end(),',','.');double d=0;auto [p,e]=std::from_chars(s.data(),s.data()+s.size(),d);if(s.empty()||e!=std::errc{}||p!=s.data()+s.size()||!std::isfinite(d)||d< -180||d>180)malformed();return d;}
std::vector<std::string_view> split(std::string_view x,char sep){std::vector<std::string_view> out;while(true){if(out.size()>=64)malformed();auto i=x.find(sep);out.push_back(trim(x.substr(0,i)));if(i==std::string_view::npos)break;x.remove_prefix(i+1);}return out;}
std::string lower(std::string_view v){std::string out(v);for(auto& c:out)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return out;}
bool hex(std::string_view v){return !v.empty()&&v.size()<=16&&std::all_of(v.begin(),v.end(),[](char c){return(c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');});}
bool safe(std::string_view s){
    if(s.size()>1024)return false;
    for(std::size_t i=0;i<s.size();){auto c=static_cast<unsigned char>(s[i++]);if(c<128){if(c<32||c==127)return false;continue;}unsigned code=0,count=0,min=0;if(c>=0xc2&&c<=0xdf){code=c&31;count=1;min=0x80;}else if(c>=0xe0&&c<=0xef){code=c&15;count=2;min=0x800;}else if(c>=0xf0&&c<=0xf4){code=c&7;count=3;min=0x10000;}else return false;
        if(count>s.size()-i)return false;while(count--){auto v=static_cast<unsigned char>(s[i++]);if((v&0xc0)!=0x80)return false;code=(code<<6)|(v&63);}if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff)||(code>=0x202a&&code<=0x202e)||(code>=0x2066&&code<=0x2069))return false;
    }return true;
}
void add(DishCatalog& out,DishEntry row,std::set<std::string>& unique){
    if(out.rows.size()+out.skipped>=rows_cap)malformed();if(row.name.empty()||!safe(row.name)||!safe(row.channel)||!safe(row.provider)||!safe(row.tuning)||!safe(row.access)||!safe(row.kind)){++out.skipped;return;}
    std::string key=std::to_string(row.orbital)+"|"+row.name+"|"+row.channel+"|"+row.provider+"|"+row.tuning+"|"+row.access+"|"+row.kind;
    if(!unique.insert(key).second){++out.skipped;return;}out.rows.push_back(std::move(row));
}
}
std::string orbital_label(double orbital){if(!std::isfinite(orbital)||orbital< -180||orbital>180)malformed();char b[64]{};std::snprintf(b,sizeof(b),"%.1f° %s",std::abs(orbital),orbital<0?"W":"E");return b;}
std::vector<DishEntry> dish_slots(){constexpr double slots[]={-30,-22,-15,-8,-5,-.8,4.8,7,9,13,16,19.2,23.5,28.2,31.5,36,39,42,45,46,49,52,53,55,56,60,66,68.5,70.5,75,80,85,90,96.5,103,140};std::vector<DishEntry> out;for(double n:slots)out.push_back({orbital_label(n),n});return out;}
std::string dish_tuning(unsigned frequency,unsigned rate,unsigned polarization){
    if(frequency<100000||frequency>100000000||rate<1000||rate>100000000||polarization>3)malformed();char b[128]{};std::snprintf(b,sizeof(b),"%.3f МГц · %c · %.3f ксимв/с",frequency/1000., "HVLR"[polarization],rate/1000.);return b;
}
DishCatalog parse_dish_text(std::string_view input){
    if(input.starts_with("\xef\xbb\xbf"))input.remove_prefix(3);if(input.empty()||input.size()>cap||input.find('\0')!=std::string_view::npos)malformed();
    std::vector<std::string_view> lines;while(!input.empty()){auto end=input.find('\n');auto row=trim(input.substr(0,end));if(row.size()>8192||lines.size()>=300000)malformed();lines.push_back(row);if(end==std::string_view::npos)break;input.remove_prefix(end+1);}
    DishCatalog out;std::set<std::string> unique;
    if(!lines.empty()&&lines[0]=="eDVB services /4/"){
        struct Tp{double orbit;std::string tuning;};std::map<std::string,Tp> transponders;enum Section{none,tps,services};auto section=none;std::string key;
        for(std::size_t i=1;i<lines.size();++i){auto row=lines[i];if(row=="transponders"){section=tps;key.clear();continue;}if(row=="services"){section=services;key.clear();continue;}if(row=="end"){section=none;continue;}if(row.empty()||row=="/")continue;
            try{
                if(section==tps){
                    if(row.starts_with("s ")){if(key.empty())malformed();auto f=split(row.substr(2),':');if(f.size()<5)malformed();auto orbit=numeric<int>(f[4]);if(orbit>1800)orbit-=3600;if(orbit< -1800||orbit>1800)malformed();
                        auto [it,ok]=transponders.emplace(key,Tp{orbit/10.,dish_tuning(numeric<unsigned>(f[0]),numeric<unsigned>(f[1]),numeric<unsigned>(f[2]))});if(!ok)++out.skipped;key.clear();if(transponders.size()>rows_cap)malformed();}
                    else{auto f=split(row,':');if(f.size()==3&&hex(f[0])&&hex(f[1])&&hex(f[2]))key=lower(row);else key.clear();}
                }else if(section==services){
                    auto f=split(row,':');if(f.size()<5||i+2>=lines.size()||!hex(f[0])||!hex(f[1])||!hex(f[2])||!hex(f[3])||!hex(f[4]))malformed();
                    auto name=lines[++i],meta=lines[++i];auto tp=transponders.find(lower(std::string(f[1])+":"+std::string(f[2])+":"+std::string(f[3])));if(tp==transponders.end())malformed();
                    std::string provider,access="FTA";for(auto field:split(meta,',')){if(field.starts_with("p:"))provider=field.substr(2);if(field.starts_with("C:"))access="CA";}
                    auto type=numeric<unsigned>(f[4],16);auto kind=type==2?"Радио":(type==1||type==0x11||type==0x16||type==0x19||type==0x1f)?"ТВ":"Другое";
                    add(out,{orbital_label(tp->second.orbit),tp->second.orbit,std::string(name),std::move(provider),tp->second.tuning,access,kind},unique);
                }
            }catch(const std::invalid_argument&){if(out.rows.size()+out.skipped>=rows_cap)throw;++out.skipped;}
        }
    }else{
        for(auto row:lines){if(row.empty()||row.starts_with("#"))continue;try{auto fields=split(row,';');if(fields.size()<2||fields.size()>7)malformed();auto field=[&](std::size_t i){return i<fields.size()?std::string(fields[i]):std::string{};};auto access=field(5);for(auto& c:access)if(c>='a'&&c<='z')c=static_cast<char>(c-32);add(out,{field(0),decimal(fields[1]),field(2),field(3),field(4),access,field(6)},unique);}catch(const std::invalid_argument&){if(out.rows.size()+out.skipped>=rows_cap)throw;++out.skipped;}}
    }
    if(out.rows.empty())throw std::invalid_argument("В каталоге DVB нет корректных записей");return out;
}
}
