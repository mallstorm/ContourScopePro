#include "contour/radio_survey.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <chrono>
#include <limits>
#include <set>
#include <stdexcept>
#include <cstdio>
namespace contour {
namespace {
constexpr std::size_t input_limit=16*1024*1024,row_limit=100000;
[[noreturn]] void malformed(){throw std::invalid_argument("Радиомонитор: неверный или слишком большой файл");}
std::string_view trim(std::string_view v){while(!v.empty()&&(v.front()==' '||v.front()=='\t'||v.front()=='\r'))v.remove_prefix(1);while(!v.empty()&&(v.back()==' '||v.back()=='\t'||v.back()=='\r'))v.remove_suffix(1);return v;}
void validate_input(std::string_view& s){if(s.starts_with("\xef\xbb\xbf"))s.remove_prefix(3);if(s.empty()||s.size()>input_limit||s.find('\0')!=std::string_view::npos)malformed();}
bool utf8(std::string_view s){
    for(std::size_t i=0;i<s.size();){auto c=static_cast<unsigned char>(s[i++]);if(c<128)continue;unsigned code=0,count=0,min=0;
        if(c>=0xc2&&c<=0xdf){code=c&31;count=1;min=0x80;}else if(c>=0xe0&&c<=0xef){code=c&15;count=2;min=0x800;}else if(c>=0xf0&&c<=0xf4){code=c&7;count=3;min=0x10000;}else return false;
        if(count>s.size()-i)return false;while(count--){auto v=static_cast<unsigned char>(s[i++]);if((v&0xc0)!=0x80)return false;code=(code<<6)|(v&63);}
        if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff))return false;
    }return true;
}
bool safe_text(std::string_view s,std::size_t max){return s.size()<=max&&utf8(s)&&std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});}
bool digits(std::string_view v,std::size_t a,std::size_t b){return v.size()>=a&&v.size()<=b&&std::all_of(v.begin(),v.end(),[](char c){return c>='0'&&c<='9';});}
template<class T>std::optional<T> number(std::string_view v,int base=10){v=trim(v);if(v.empty())return{};T n{};auto [p,e]=std::from_chars(v.data(),v.data()+v.size(),n,base);if(e!=std::errc{}||p!=v.data()+v.size())malformed();return n;}
std::optional<double> decimal(std::string_view v){v=trim(v);if(v.empty())return{};double n{};auto [p,e]=std::from_chars(v.data(),v.data()+v.size(),n);if(e!=std::errc{}||p!=v.data()+v.size()||!std::isfinite(n))malformed();return n;}
std::optional<std::uint64_t> tower_id(std::string_view v){v=trim(v);if(v.starts_with("0x")||v.starts_with("0X"))return number<std::uint64_t>(v.substr(2),16);return number<std::uint64_t>(v);}
std::optional<RadioPoint> point(std::string_view lat,std::string_view lon){auto a=decimal(lat),o=decimal(lon);if(!a&&!o)return{};if(!a||!o||*a< -90||*a>90||*o< -180||*o>180)malformed();return RadioPoint{*a,*o};}
std::optional<int> bounded(std::string_view v,int lo,int hi){auto n=number<int>(v);if(n&&(*n<lo||*n>hi))malformed();return n;}
std::vector<std::string> csv_row(std::string_view s,std::size_t& pos){
    std::vector<std::string> fields;std::size_t row_bytes=0;
    while(true){
        if(fields.size()>=16)malformed();std::string value;
        if(pos<s.size()&&s[pos]=='"'){++pos;bool ended=false;while(pos<s.size()){
            char c=s[pos++];if(c=='"'){if(pos<s.size()&&s[pos]=='"'){++pos;value+='"';}else{ended=true;break;}}else value+=c;
            if(value.size()>16384)malformed();
        }if(!ended)malformed();if(pos<s.size()&&s[pos]!=','&&s[pos]!='\r'&&s[pos]!='\n')malformed();}
        else{auto start=pos;while(pos<s.size()&&s[pos]!=','&&s[pos]!='\n'&&s[pos]!='\r'){if(s[pos]=='"')malformed();++pos;}if(pos-start>16384)malformed();value.assign(s.substr(start,pos-start));}
        row_bytes+=value.size();if(row_bytes>32768||!utf8(value))malformed();fields.push_back(std::move(value));
        if(pos==s.size())break;if(s[pos]==','){++pos;continue;}if(s[pos]=='\r'){++pos;if(pos<s.size()&&s[pos]=='\n')++pos;else malformed();}else if(s[pos]=='\n')++pos;else malformed();break;
    }return fields;
}
std::vector<std::string_view> split(std::string_view s,char separator){std::vector<std::string_view> out;while(true){if(out.size()>=64)malformed();auto p=s.find(separator);out.push_back(trim(s.substr(0,p)));if(p==std::string_view::npos)break;s.remove_prefix(p+1);}return out;}
std::string normalized_rat(std::string_view a){if(a=="LTE"||a=="L")return"L";if(a=="NR"||a=="N")return"N";if(a=="GSM"||a=="G")return"G";if(a=="WCDMA"||a=="W")return"W";if(a=="TD-SCDMA"||a=="T")return"T";if(a=="CDMA"||a=="C")return"C";return{};}
double wrap(double a){while(a>180)a-=360;while(a< -180)a+=360;return a;}
}
RadioImport<SurveySample> parse_android_survey_csv(std::string_view s){
    validate_input(s);std::size_t pos=0;auto header=csv_row(s,pos);
    const std::vector<std::string> expected={"time","sim","rat","serving","mcc","mnc","area","cid","pci","channel","dbm","detail","measured","latitude","longitude","accuracy"};
    if(header!=expected)throw std::invalid_argument("Нужен CSV журнала Android ContourScope Pro");
    RadioImport<SurveySample> out;
    while(pos<s.size()){
        if(out.rows.size()+out.skipped>=row_limit)malformed();auto f=csv_row(s,pos);
        if(f.size()==1&&f[0].empty())continue;if(f.size()!=16)malformed();
        try{
            SurveySample x;auto t=number<std::int64_t>(f[0]);if(!t||*t<0||*t>4102444800000LL||!safe_text(f[1],256)||!safe_text(f[2],64)||f[2].empty())malformed();
            x.time=*t;x.sim=std::move(f[1]);x.rat=std::move(f[2]);
            if(!f[3].empty()){if(f[3]=="0")x.serving=false;else if(f[3]=="1")x.serving=true;else malformed();}
            if(!f[4].empty()&&!digits(f[4],3,3))malformed();if(!f[5].empty()&&!digits(f[5],2,3))malformed();
            x.mcc=std::move(f[4]);x.mnc=std::move(f[5]);x.area=number<std::uint64_t>(f[6]);x.cid=number<std::uint64_t>(f[7]);if(x.cid&&*x.cid>68719476735ull)malformed();
            x.dbm=bounded(f[10],-180,-1);x.point=point(f[13],f[14]);x.accuracy=decimal(f[15]);if(x.accuracy&&(*x.accuracy<0||*x.accuracy>1000000))malformed();
            out.rows.push_back(std::move(x));
        }catch(const std::invalid_argument&){++out.skipped;}
    }if(out.rows.empty())throw std::invalid_argument("В журнале нет корректных измерений");return out;
}
RadioImport<CellTower> parse_android_clf(std::string_view s){
    validate_input(s);RadioImport<CellTower> out;std::set<std::string> unique;
    while(!s.empty()){
        auto end=s.find('\n');auto row=trim(s.substr(0,end));if(end==std::string_view::npos)s={};else s.remove_prefix(end+1);
        if(row.empty()||row.starts_with("#"))continue;if(out.rows.size()+out.skipped>=row_limit||row.size()>32768)malformed();
        try{
            if(!utf8(row))malformed();auto f=split(row,';');CellTower t;
            if(f.size()!=12)malformed(); // Exact ContourScope Android .clf export, no guessed formats.
            if(!(f[0].empty()||f[0]=="G"||f[0]=="L"||f[0]=="N"||f[0]=="C"||f[0]=="W"||f[0]=="T")||!digits(f[1],3,3)||!digits(f[2],2,3))malformed();
            t.rat=f[0];t.mcc=f[1];t.mnc=f[2];auto a=tower_id(f[3]),cid=tower_id(f[4]);if(!a||!cid||*cid>68719476735ull)malformed();t.area=*a;t.cid=*cid;
            t.pci=bounded(f[5],0,65535);t.channel=bounded(f[6],0,100000000);t.point=point(f[7],f[8]);t.accuracy=bounded(f[9],0,1000000);t.bearing=bounded(f[11],0,359);if(!safe_text(f[10],500))malformed();t.name=f[10];
            auto k=t.rat+"|"+t.mcc+"|"+t.mnc+"|"+std::to_string(t.area)+"|"+std::to_string(t.cid)+"|"+(t.pci?std::to_string(*t.pci):"");
            if(!unique.insert(k).second){++out.skipped;continue;}out.rows.push_back(std::move(t));
        }catch(const std::invalid_argument&){++out.skipped;}
    }if(out.rows.empty())throw std::invalid_argument("Нужен CLF из экспорта ContourScope; корректных станций нет");return out;
}
std::int64_t android_survey_timestamp(std::string_view v){
    if(v.size()<20||v.size()>24||v[4]!='-'||v[7]!='-'||v[10]!='T'||v[13]!=':'||v[16]!=':'||v.back()!='Z')malformed();
    auto fixed=[&](std::size_t at,std::size_t n){auto s=v.substr(at,n);if(!digits(s,n,n))malformed();return *number<unsigned>(s);};
    auto year=fixed(0,4),month=fixed(5,2),day=fixed(8,2),hour=fixed(11,2),minute=fixed(14,2),second=fixed(17,2);
    std::chrono::year_month_day date{std::chrono::year(static_cast<int>(year)),std::chrono::month(month),std::chrono::day(day)};
    if(year<1970||year>2100||!date.ok()||hour>23||minute>59||second>59)malformed();
    unsigned ms=0;if(v.size()>20){if(v[19]!='.')malformed();auto frac=v.substr(20,v.size()-21);if(frac.empty()||frac.size()>3||!digits(frac,frac.size(),frac.size()))malformed();ms=*number<unsigned>(frac);for(std::size_t n=frac.size();n<3;n++)ms*=10;}
    else if(v[19]!='Z')malformed();
    using namespace std::chrono;
    return duration_cast<milliseconds>((sys_days(date)+hours(hour)+minutes(minute)+seconds(second)+milliseconds(ms)).time_since_epoch()).count();
}
std::string radio_data_class(std::uint32_t bits){
    if(!bits)return"Нет класса данных";
    struct Value{std::uint32_t bit;const char* title;};constexpr Value values[]={{1,"GPRS"},{2,"EDGE"},{4,"UMTS"},{8,"HSDPA"},{16,"HSUPA"},{32,"LTE Advanced"},{64,"5G NR NSA"},{128,"5G NR SA"},{65536,"CDMA 1xRTT"},{131072,"EVDO"},{262144,"EVDO Rev A"},{524288,"EVDV"},{1048576,"3xRTT"},{2097152,"EVDO Rev B"},{4194304,"UMB"},{0x80000000u,"Другой класс"}};
    std::string out;for(const auto& v:values)if(bits&v.bit){if(!out.empty())out+=" / ";out+=v.title;bits&=~v.bit;}if(bits){char b[16]{};std::snprintf(b,sizeof(b),"0x%08X",bits);if(!out.empty())out+=" / ";out+="Неизвестный класс ";out+=b;}return out;
}
std::string radio_registration(int s){switch(s){case 0:return"Нет сети";case 1:return"Не зарегистрирован";case 2:return"Поиск сети";case 3:return"Домашняя сеть";case 4:return"Роуминг";case 5:return"Партнёрская сеть";case 6:return"Регистрация отклонена";default:return"Неизвестно";}}
std::string radio_connectivity(int s){switch(s){case 0:return"Не подключён";case 1:return"Локальный доступ";case 2:return"Ограниченный Интернет";case 3:return"Интернет (оценка Windows)";default:return"Неизвестно";}}
std::optional<unsigned> radio_signal_bars(unsigned raw){return raw<=5?std::optional<unsigned>(raw):std::nullopt;}
bool survey_matches(const SurveySample& s,const CellTower& t){auto rat=normalized_rat(s.rat);return !rat.empty()&&rat==t.rat&&s.area&&s.cid&&!s.mcc.empty()&&!s.mnc.empty()&&s.mcc==t.mcc&&s.mnc==t.mnc&&*s.area==t.area&&*s.cid==t.cid;}
RadioMapProjection project_radio_map(const std::vector<SurveySample>& samples,const std::vector<CellTower>& towers,bool include_neighbor){
    if(samples.size()>row_limit||towers.size()>row_limit)malformed();struct Raw{RadioPoint p;std::optional<int> dbm;bool station;std::size_t index;};std::vector<Raw> raw;
    auto valid=[](const RadioPoint& p){return std::isfinite(p.lat)&&std::isfinite(p.lon)&&p.lat>=-90&&p.lat<=90&&p.lon>=-180&&p.lon<=180;};
    for(std::size_t i=0;i<samples.size();i++){const auto& a=samples[i];if(a.point&&valid(*a.point)&&(include_neighbor||a.serving!=false))raw.push_back({*a.point,a.dbm,false,i});}
    constexpr double rad=3.14159265358979323846/180;double ref_lon=0,lo_lat=90,hi_lat=-90,lo_lon=180,hi_lon=-180;const bool has_samples=!raw.empty();
    if(has_samples){double ss=0,cc=0;for(const auto& a:raw){ss+=std::sin(a.p.lon*rad);cc+=std::cos(a.p.lon*rad);lo_lat=std::min(lo_lat,a.p.lat);hi_lat=std::max(hi_lat,a.p.lat);}
        ref_lon=std::hypot(ss,cc)<1e-10?raw.front().p.lon:std::atan2(ss,cc)/rad;for(const auto& a:raw){auto n=wrap(a.p.lon-ref_lon);lo_lon=std::min(lo_lon,n);hi_lon=std::max(hi_lon,n);}}
    const auto lon_margin=0.18/std::max(0.01,std::cos((lo_lat+hi_lat)*0.5*rad));
    for(std::size_t i=0;i<towers.size();i++)if(towers[i].point&&valid(*towers[i].point)){const auto& a=*towers[i].point;auto lon=wrap(a.lon-ref_lon);
        if(has_samples&&(a.lat<lo_lat-0.18||a.lat>hi_lat+0.18||lon<lo_lon-lon_margin||lon>hi_lon+lon_margin))continue;
        raw.push_back({a,{},true,i});}
    RadioMapProjection out;if(raw.empty())return out;
    constexpr double pi=3.14159265358979323846;double sin=0,cos=0,lat=0;
    // Circular mean avoids an artificial world-spanning path at the antimeridian.
    for(const auto& a:raw){sin+=std::sin(a.p.lon*pi/180);cos+=std::cos(a.p.lon*pi/180);lat+=a.p.lat;}
    out.center_lat=lat/raw.size();out.center_lon=std::hypot(sin,cos)<1e-10?raw.front().p.lon:std::atan2(sin,cos)*180/pi;
    auto lat_cos=std::max(0.01,std::cos(out.center_lat*pi/180));double xmin=1e12,xmax=-1e12,ymin=1e12,ymax=-1e12;
    for(const auto& a:raw){double x=wrap(a.p.lon-out.center_lon)*111.195*lat_cos,y=(a.p.lat-out.center_lat)*111.195;xmin=std::min(xmin,x);xmax=std::max(xmax,x);ymin=std::min(ymin,y);ymax=std::max(ymax,y);out.points.push_back({x,y,a.dbm,a.station,a.index});}
    out.width_km=std::max(0.05,xmax-xmin);out.height_km=std::max(0.05,ymax-ymin);
    const double xmid=(xmin+xmax)/2,ymid=(ymin+ymax)/2;for(auto& p:out.points){p.x-=xmid;p.y-=ymid;}
    return out;
}
}
