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
DishCatalog bundled_dish_slots(){
    // Same static metadata as Android v1.10.36; no live reception/access assertion.
    constexpr auto data=R"DVB_SLOTS(177.0W C-band NSS 9;-177.1
139.0W C-band SES 22;-139.1
135.0W C-band SES 19;-135.1
133.0W C-band Galaxy 33;-133.1
133.0W Ku-band Galaxy 33;-133.0
131.0W C-band SES 21;-131.1
127.0W C-band Galaxy 37/Horizons 4;-127.1
125.0W C-band Galaxy 30;-125.1
123.0W C-band Galaxy 18;-123.1
123.0W Ku-band Galaxy 18;-123.0
121.0W C-band Galaxy 31;-121.1
119.0W Anik F3 & T8 & EchoStar 14;-119.0
116.9W C-band Eutelsat 117 West A/B;-117.0
116.9W Ku-band Eutelsat 117 West A/B;-116.9
114.9W C-band Eutelsat 115 West B;-115.0
114.9W Ku-band Eutelsat 115 West B;-114.9
110.0W EchoStar 10/11;-110.0
107.3W C-band Anik F1R/G1;-107.4
105.0W C-band EchoStar 105/SES 11;-105.1
105.0W Ku-band EchoStar 105/SES 11;-105.0
102.9W Ka-band T12 & SES 18;-103.1
102.9W C-band T12 & SES 18;-103.0
100.9W C-band T16 & SES 1;-101.0
100.9W Ku-band T16 & SES 1;-100.9
99.1W C-band Galaxy 16 & T11/T14;-99.2
99.1W Ku-band Galaxy 16 & T11/T14;-99.1
97.0W C-band Galaxy 19;-97.1
97.0W Ku-band Galaxy 19;-97.0
93.1W C-band Galaxy 35;-93.2
91.0W C-band Galaxy 32 & Nimiq 6;-91.1
89.0W C-band Galaxy 36;-89.1
87.1W C-band SES 2 & TKSat 1;-87.2
87.1W Ku-band SES 2 & TKSat 1;-87.1
84.0W C-band Star One D1;-84.1
81.0W Arsat 2;-81.0
78.8W Sky Mexico 1;-78.8
77.0W QuetzSat 1;-77.0
75.0W C-band Star One C3;-75.1
73.9W Hispasat 74W-1;-73.9
72.7W Nimiq 5;-72.7
71.8W Arsat 1;-71.8
70.0W C-band Star One C4/D2;-70.1
70.0W Ku-band Star One C4/D2;-70.0
67.0W SES 10;-67.0
65.1W C-band Eutelsat 65 West A;-65.2
65.1W Ku-band Eutelsat 65 West A;-65.1
63.0W Telstar 19 Vantage;-63.0
61.5W EchoStar 16;-61.5
61.0W C-band Amazonas 3/5/Nexus;-61.1
61.0W Ku-band Amazonas 3/5/Nexus;-61.0
58.0W C-band Intelsat 21;-58.1
58.0W Ku-band Intelsat 21;-58.0
55.5W C-band Intelsat 34;-55.6
53.0W Intelsat 23;-53.0
47.5W C-band SES 14;-47.6
45.0W C-band Intelsat 14;-45.1
45.0W Ku-band Intelsat 14;-45.0
43.1W Sky Brasil 1;-43.1
40.5W C-band SES 6;-40.6
40.5W Ku-band SES 6;-40.5
37.5W C-band NSS 10;-37.6
37.5W Telstar 11N;-37.5
34.5W C-band Intelsat 35e;-34.6
34.5W Ku-band Intelsat 35e;-34.5
30.0W Hispasat 30W-5/30W-6;-30.0
24.5W Alcomsat 1;-24.5
22.0W C-band SES 4;-22.1
22.0W Ku-band SES 4;-22.0
18.0W C-band Intelsat 37e;-18.1
18.0W Ku-band Intelsat 37e;-18.0
15.0W Telstar 12 Vantage;-15.0
14.0W C-band Express AM8;-14.1
14.0W Ku-band Express AM8;-14.0
8.0W C-band Eutelsat 8 West B;-8.1
8.0W Ku-band Eutelsat 8 West B;-8.0
7.0W Nilesat 201/301 & Eutelsat 7 West A;-7.0
5.0W Eutelsat 5 West B;-5.0
4.0W Dror 1;-4.0
3.0W C-band ABS 3A;-3.1
3.0W Ku-band ABS 3A;-3.0
0.8W C-band Thor 5/6/7 & Intelsat 10-02;-0.9
0.8W Ku-band Thor 5/6/7 & Intelsat 10-02;-0.8
1.9E BulgariaSat 1;1.9
3.0E Ku-band Eutelsat 3B & Rascom QAF 1R;3.0
3.0E C-band Eutelsat 3B & Rascom QAF 1R;3.1
4.8E Ku-band Astra 4A & SES 5;4.8
4.8E C-band Astra 4A & SES 5;4.9
7.0E Eutelsat 7C;7.0
9.0E Ku-band Eutelsat 9B & Ka-Sat 9A;9.0
9.0E Ka-band Eutelsat 9B & Ka-Sat 9A;9.2
10.0E Ku-band Eutelsat 10B;10.0
10.0E C-band Eutelsat 10B;10.1
13.0E Hotbird 13F/13G;13.0
16.0E Ku-band Eutelsat 16D;16.0
16.0E Ka-band Eutelsat 16D;16.2
17.0E Ku-band Amos 17;17.0
17.0E C-band Amos 17;17.1
19.2E Astra 1N/1P;19.2
20.0E C-band Arabsat 5C;20.1
21.5E Eutelsat 21B;21.5
23.5E Astra 3C;23.5
25.5E Ku-band Es'hail 1;25.5
25.5E Ka-band Es'hail 1;25.7
26.0E Ku-band Badr 7/8 & Es'hail 2;26.0
26.0E C-band Badr 7/8 & Es'hail 2;26.1
28.2E Astra 2E/2F/2G;28.2
30.5E Arabsat 5A/6A;30.5
31.0E Türksat 5A;31.0
36.0E Eutelsat 36D & Express AMU1;36.0
38.2E C-band Paksat MM1;38.3
39.0E Hellas Sat 3/4;39.0
40.0E Ku-band Express AM7;40.0
40.0E C-band Express AM7;40.1
42.0E Ku-band Türksat 3A/4A/5B/6A;42.0
42.0E Ka-band Türksat 3A/4A/5B/6A;42.2
42.5E Ku-band NigComSat 1R;42.5
42.5E C-band NigComSat 1R;42.6
45.1E Azerspace 2/Intelsat 38;45.1
46.0E Ku-band Azerspace 1;46.0
46.0E C-band Azerspace 1;46.1
49.0E C-band Yamal 601;49.1
50.0E Türksat 4B;50.0
51.5E Ku-band Belintersat 1;51.5
51.5E C-band Belintersat 1;51.6
52.0E TurkmenÄlem/MonacoSat;52.0
52.5E Al Yah 1;52.5
53.0E Express AM6;53.0
54.9E G-Sat 16 & Yamal 402;54.9
56.0E Express AT2;56.0
57.0E Ku-band NSS 12;57.0
57.0E C-band NSS 12;57.1
58.5E KazSat 3;58.5
62.0E Ku-band Intelsat 39;62.0
62.0E C-band Intelsat 39;62.1
65.0E Amos 4;65.0
66.0E Ku-band Intelsat 17;66.0
66.0E C-band Intelsat 17;66.1
68.5E Ku-band Intelsat 20/36;68.5
68.5E C-band Intelsat 20/36;68.6
70.5E Eutelsat 70B;70.5
72.1E C-band Intelsat 22;72.2
75.0E Ku-band ABS 2/2A;75.0
75.0E C-band ABS 2/2A;75.1
76.5E Ku-band Apstar 7;76.5
76.5E C-band Apstar 7;76.6
78.5E Ku-band Thaicom 6/8;78.5
78.5E C-band Thaicom 6/8;78.6
80.0E Express 80;80.0
83.0E Ku-band G-Sat 10/24/30;83.0
83.0E C-band G-Sat 10/24/30;83.1
86.5E KazSat 2;86.5
87.5E C-band ChinaSat 12;87.6
88.0E Ku-band ST 2;88.0
88.0E C-band ST 2;88.1
90.0E Ku-band Yamal 401;90.0
90.0E C-band Yamal 401;90.1
91.5E Ku-band Measat 3b/3d;91.5
91.5E C-band Measat 3b/3d;91.6
93.5E Ku-band G-Sat 15/17;93.5
93.5E C-band G-Sat 15/17;93.6
95.0E SES 8/12;95.0
96.5E C-band Express 103;96.6
97.3E G-Sat 9;97.3
98.0E C-band ChinaSat 11;98.1
100.5E Ku-band AsiaSat 5;100.5
100.5E C-band AsiaSat 5;100.6
103.0E Ku-band Express AMU3;103.0
103.0E C-band Express AMU3;103.1
105.5E C-band AsiaSat 7;105.6
108.1E S-band SES 7/9 & Merah Putih;107.9
108.1E Ku-band SES 7/9 & Merah Putih;108.1
108.1E C-band SES 7/9 & Merah Putih;108.2
113.0E Koreasat 5A;113.0
115.5E C-band ChinaSat 6E;115.6
116.0E Koreasat 6A/7;116.0
118.0E Telkom 3S;118.0
119.1E Ku-band Bangladesh 1;119.1
119.1E C-band Bangladesh 1;119.2
120.0E C-band AsiaSat 6/Thaicom 7;120.1
122.0E Ku-band AsiaSat 9;122.0
122.0E C-band AsiaSat 9;122.1
124.0E JCSAT 4B;124.0
125.0E Ku-band ChinaSat 6D;125.0
125.0E C-band ChinaSat 6D;125.1
128.0E JCSAT 3A;128.0
128.5E Ku-band LaoSat 1;128.5
128.5E C-band LaoSat 1;128.6
130.5E C-band ChinaSat 6C;130.6
131.9E Vinasat 1/2;131.9
134.0E Ku-band Apstar 6C;134.0
134.0E C-band Apstar 6C;134.1
138.0E Ku-band Telstar 18 Vantage;138.0
138.0E C-band Telstar 18 Vantage;138.1
140.0E Express AM5;140.0
144.0E JCSAT 144C;144.0
145.0E C-band Express AMU7;145.1
146.0E C-band Nusantara Satu;146.1
150.5E C-band BRIsat;150.6
154.0E JCSAT 2B;154.0
156.0E Optus 10;156.0
159.0E C-band ABS 6;159.1
160.0E Measat 3a & Koreasat 6;160.0
162.0E Superbird B3;162.0
166.0E Ku-band Intelsat 19;166.0
166.0E C-band Intelsat 19;166.1
169.0E C-band Horizons 3e;169.1
172.0E Ku-band Eutelsat 172B;172.0
172.0E C-band Eutelsat 172B;172.1
180.0E Ku-band Intelsat 18;180.0
180.0E C-band Intelsat 18;180.1
)DVB_SLOTS";
    return parse_dish_text(data);
}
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
