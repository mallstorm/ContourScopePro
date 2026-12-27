#include "contour/iptv.hpp"
#include "contour/stream_probe.hpp"
#include <charconv>
#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::size_t max_playlist=1024*1024,max_channels=4096,max_json=1024*1024;
std::string metadata(std::string s,std::size_t max=240) {
    s=trim(s);if(s.size()>max||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;}))throw std::invalid_argument("Недопустимые метаданные канала");
    try{(void)Json(s).dump();}catch(...){throw std::invalid_argument("Список каналов должен быть UTF-8");}
    return s;
}
std::string ascii_lower(std::string s){for(auto& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}
std::string archive_template(std::string s){
    s=trim(s);
    if(s.size()>4096||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<=32||c>=127||c=='#'||c=='|'||c=='\\';}))throw std::invalid_argument("Некорректный шаблон архива");
    return s;
}
unsigned archive_days(std::string_view val){unsigned n=0;auto [ptr,ec]=std::from_chars(val.data(),val.data()+val.size(),n);return ec==std::errc{}&&ptr==val.data()+val.size()&&n<=365?n:0;}
TvChannel parse_info(std::string line) {
    bool quoted=false;std::size_t comma=std::string::npos;for(std::size_t i=8;i<line.size();++i){if(line[i]=='"')quoted=!quoted;else if(!quoted&&line[i]==','){comma=i;break;}}
    if(comma==std::string::npos||quoted)throw std::invalid_argument("Неверный EXTINF");
    TvChannel c;bool invalid_archive=false;c.name=metadata(line.substr(comma+1));auto attrs=line.substr(8,comma-8);
    // Read quoted attributes only. No arbitrary VLC options or HTTP headers.
    std::size_t pos=0;while(pos<attrs.size()){
        while(pos<attrs.size()&&std::isspace(static_cast<unsigned char>(attrs[pos])))++pos;
        auto start=pos;while(pos<attrs.size()&&!std::isspace(static_cast<unsigned char>(attrs[pos]))&&attrs[pos]!='=')++pos;
        auto key=ascii_lower(attrs.substr(start,pos-start));if(pos==attrs.size())break;if(attrs[pos]!='=')continue;
        ++pos;if(pos>=attrs.size()||attrs[pos]!='"'){while(pos<attrs.size()&&!std::isspace(static_cast<unsigned char>(attrs[pos])))++pos;continue;}
        auto end=attrs.find('"',++pos);if(end==std::string::npos)throw std::invalid_argument("Неверный атрибут EXTINF");
        auto val=attrs.substr(pos,end-pos);pos=end+1;
        if(key=="tvg-id")c.id=metadata(val);else if(key=="group-title")c.group=metadata(val);else if(key=="tvg-name"&&c.name.empty())c.name=metadata(val);
        else if(key=="catchup"||key=="tvg-rec"){try{c.catchup=ascii_lower(metadata(val,48));}catch(...){c.catchup.clear();}}
        else if(key=="catchup-source"){try{c.catchup_source=archive_template(val);}catch(...){c.catchup_source.clear();invalid_archive=true;}}
        else if(key=="catchup-days"||key=="timeshift")c.catchup_days=archive_days(trim(val));
    }
    if(invalid_archive)c.catchup="invalid";
    return c;
}
}
std::int64_t xmltv_time(std::string_view input){
    // Require an exact timestamp and numeric UTC offset. Missing or named timezones are ambiguous.
    if(input.size()!=20||input[14]!=' '||(input[15]!='+'&&input[15]!='-'))throw std::invalid_argument("XMLTV: требуется дата YYYYMMDDHHMMSS ±HHMM");
    auto num=[&](std::size_t pos,std::size_t len){int n=0;for(std::size_t i=pos;i<pos+len;++i){char c=input[i];if(c<'0'||c>'9')throw std::invalid_argument("XMLTV: неверная дата");n=n*10+c-'0';}return n;};
    const int y=num(0,4),m=num(4,2),d=num(6,2),h=num(8,2),min=num(10,2),s=num(12,2),oh=num(16,2),om=num(18,2);
    using namespace std::chrono;
    const year_month_day date{year(y),month(static_cast<unsigned>(m)),day(static_cast<unsigned>(d))};
    if(y<1900||y>2200||!date.ok()||h>23||min>59||s>59||oh>14||om>59||(oh==14&&om))throw std::invalid_argument("XMLTV: неверная дата");
    return duration_cast<seconds>(sys_days(date).time_since_epoch()).count()+h*3600+min*60+s-(input[15]=='+'?1:-1)*(oh*3600+om*60);
}
Json tv_program_json(const TvProgram& p){
    auto channel=metadata(p.channel),title=metadata(p.title,512);
    constexpr std::int64_t first=-2208988800LL,last=7318114560LL;
    if(channel.empty()||title.empty()||p.start<first||p.end>last||p.end<=p.start||p.end-p.start>7*86400)throw std::invalid_argument("Некорректная передача EPG");
    return {{"channel",channel},{"title",title},{"start",p.start},{"end",p.end}};
}
TvProgram tv_program_from_json(const Json& v){
    if(!v.is_object())throw std::invalid_argument("Некорректная запись EPG");
    TvProgram p{v.at("channel").get<std::string>(),v.at("title").get<std::string>(),v.at("start").get<std::int64_t>(),v.at("end").get<std::int64_t>()};
    auto checked=tv_program_json(p);p.channel=checked.at("channel").get<std::string>();p.title=checked.at("title").get<std::string>();return p;
}
const TvProgram* current_program(const std::vector<TvProgram>& programs,std::string_view channel,std::int64_t now){
    if(channel.empty())return nullptr;
    const TvProgram* best=nullptr;for(const auto& p:programs)if(p.channel==channel&&p.start<=now&&now<p.end&&(!best||p.start>best->start))best=&p;
    return best;
}
const TvProgram* last_past_program(const std::vector<TvProgram>& programs,std::string_view channel,std::int64_t now){
    if(channel.empty())return nullptr;const TvProgram* last=nullptr;
    for(const auto& p:programs)if(p.channel==channel&&p.end<=now&&(!last||p.end>last->end||(p.end==last->end&&p.start>last->start)))last=&p;
    return last;
}
std::optional<std::string> archive_url(const TvChannel& c,std::int64_t start,std::int64_t end,std::int64_t now){
    try{
        if(start<0||end<=start||end>now||now>7318114560LL||end-start>7*86400||c.catchup_days>365)return {};
        if(c.catchup_days&&now-start>std::int64_t(c.catchup_days)*86400)return {};
        auto mode=ascii_lower(trim(c.catchup));auto src=archive_template(c.catchup_source);
        if((mode.empty()&&src.empty()&&!c.catchup_days)||mode=="invalid"||mode=="none"||mode=="disabled"||mode=="0")return {};
        auto base=Url::parse(validate_stream_url(c.url));std::string ref;
        auto replace=[](std::string& v,std::string_view key,const std::string& value){std::size_t pos=0;while((pos=v.find(key,pos))!=std::string::npos){v.replace(pos,key.size(),value);pos+=value.size();}};
        if(!src.empty()){
            using namespace std::chrono;
            auto date=sys_seconds(seconds(start));auto day=floor<days>(date);auto ymd=year_month_day(day);auto clock=hh_mm_ss(date-day);
            auto two=[](int n){return (n<10?"0":"")+std::to_string(n);};
            for(const auto& k:{"${start}","{utc}","${timestamp}"})replace(src,k,std::to_string(start));
            for(const auto& k:{"${end}","{utcend}"})replace(src,k,std::to_string(end));
            for(const auto& k:{"${duration}","{duration}"})replace(src,k,std::to_string(end-start));
            for(const auto& k:{"${offset}","{offset}"})replace(src,k,std::to_string(now-start));
            for(const auto& k:{"{lutc}","${now}"})replace(src,k,std::to_string(now));
            replace(src,"{Y}",std::to_string(int(ymd.year())));replace(src,"{m}",two(unsigned(ymd.month())));replace(src,"{d}",two(unsigned(ymd.day())));
            replace(src,"{H}",two(static_cast<int>(clock.hours().count())));replace(src,"{M}",two(static_cast<int>(clock.minutes().count())));replace(src,"{S}",two(static_cast<int>(clock.seconds().count())));
            if(src.find_first_of("{}$")!=std::string::npos)return {};
            if(mode=="append"){
                if(!src.starts_with("?")&&!src.starts_with("&"))return {};
                bool has_query=base.path.find('?')!=std::string::npos;if(src.front()=='?'&&has_query)src.front()='&';else if(src.front()=='&'&&!has_query)src.front()='?';
                ref=base.string()+src;
            }else ref=src;
        }else if(mode=="flussonic"||mode=="fs"||mode=="flussonic-hls"||mode=="flussonic-ts"){
            auto q=base.path.find('?');auto path=base.path.substr(0,q);auto query=q==std::string::npos?std::string{}:base.path.substr(q);
            if(path.find_last_of('/')==std::string::npos)return {};
            auto suffix=mode=="flussonic-hls"||(mode!="flussonic-ts"&&path.ends_with(".m3u8"))?".m3u8":".ts";
            ref=base.origin()+path.substr(0,path.find_last_of('/')+1)+"timeshift_abs-"+std::to_string(start)+suffix+query;
        }else if(mode.empty()||mode=="default"||mode=="append"||mode=="shift"||mode=="1"||mode=="yes"){
            ref=base.string()+(base.path.find('?')==std::string::npos?"?":"&")+"utc="+std::to_string(start)+"&lutc="+std::to_string(now);
        }else return {};
        auto result=same_origin_stream_ref(base,ref);if(!result||result->string().size()>4096)return {};
        return validate_stream_url(result->string());
    }catch(...){return {};}
}
bool supports_archive(const TvChannel& channel){return archive_url(channel,1799996100,1799996400,1800000000).has_value();}
std::string MulticastEndpoint::string()const{return std::string(rtp?"rtp://":"udp://")+"@"+group+":"+std::to_string(port);}
MulticastEndpoint parse_multicast_url(const std::string& raw){
    auto text=trim(raw);auto folded=ascii_lower(text);bool rtp=folded.starts_with("rtp://");
    if(!rtp&&!folded.starts_with("udp://"))throw std::invalid_argument("Требуется udp:// или rtp://");
    text=text.substr(6);if(text.starts_with("@"))text.erase(0,1);
    auto colon=text.find(':');if(colon==std::string::npos||text.find(':',colon+1)!=std::string::npos)throw std::invalid_argument("Требуется IPv4 multicast:порт");
    auto group=Subnet4::ip(text.substr(0,colon));auto top=group>>24;
    if(top<224||top>239||(group&0xffffff00u)==0xe0000000u||top==232)throw std::invalid_argument("Нужна IPv4 multicast-группа, не служебная или source-specific");
    auto port_text=text.substr(colon+1);unsigned unsigned_port{};auto [end,ec]=std::from_chars(port_text.data(),port_text.data()+port_text.size(),unsigned_port);
    if(ec!=std::errc{}||end!=port_text.data()+port_text.size()||unsigned_port<1024||unsigned_port>65535)throw std::invalid_argument("Допустим порт IPTV 1024–65535");
    return {rtp,Subnet4::text(group),static_cast<unsigned short>(unsigned_port)};
}
std::vector<MulticastEndpoint> multicast_range(const std::string& cidr,unsigned short port,bool rtp){
    auto net=Subnet4::parse(cidr);if(net.prefix<27||net.prefix>32||(net.network()>>24)!=239||(net.broadcast()>>24)!=239||port<1024)throw std::invalid_argument("Только административный multicast 239/8, максимум 32 группы (/27.../32)");
    std::vector<MulticastEndpoint> out;for(auto ip=std::uint64_t(net.network());ip<=net.broadcast();++ip)out.push_back({rtp,Subnet4::text(static_cast<std::uint32_t>(ip)),port});return out;
}
std::string validate_udpxy(const std::string& raw){
    auto url=Url::parse(validate_stream_url(raw));auto ip=Subnet4::ip(url.host);auto top=ip>>24;
    if(!(top==10||top==127||(ip&0xfff00000u)==0xac100000u||(ip&0xffff0000u)==0xc0a80000u)||(ip&255u)==255u)throw std::invalid_argument("udpxy: только локальный частный IPv4 адрес");
    if(url.path!="/"||!url.port)throw std::invalid_argument("udpxy: базовый URL только схема, адрес и порт");
    return url.origin();
}
std::string playback_url(const std::string& source,const std::string& udpxy){
    auto s=ascii_lower(trim(source));
    if(!s.starts_with("udp://")&&!s.starts_with("rtp://"))return validate_stream_url(source);
    auto ep=parse_multicast_url(source);if(udpxy.empty())throw std::invalid_argument("Для воспроизведения multicast настройте локальный udpxy");
    return validate_udpxy(udpxy)+"/"+(ep.rtp?"rtp/":"udp/")+ep.group+":"+std::to_string(ep.port);
}
std::span<const unsigned char> multicast_ts_payload(std::span<const unsigned char> packet,bool rtp){
    if(rtp){
        if(packet.size()<12||(packet[0]>>6)!=2)return {};
        auto type=packet[1]&127u;if(type!=33&&type<96)return {};
        std::size_t offset=12+4*(packet[0]&15u),end=packet.size();if(offset>end)return {};
        if(packet[0]&0x10){if(offset+4>end)return {};offset+=4+4*((std::size_t(packet[offset+2])<<8)|packet[offset+3]);if(offset>end)return {};}
        if(packet[0]&0x20){auto pad=packet.back();if(!pad||pad>end-offset)return {};end-=pad;}
        packet=packet.subspan(offset,end-offset);
    }
    return complete_clear_ts(packet)?packet:std::span<const unsigned char>{};
}
std::string validate_stream_url(const std::string& input) {
    if(input.find('#')!=std::string::npos||input.find('|')!=std::string::npos||std::any_of(input.begin(),input.end(),[](unsigned char c){return c>=128;}))throw std::invalid_argument("Недопустимая ссылка потока");
    try{return Url::parse(input).string();}catch(...){throw std::invalid_argument("Допустим только HTTP(S), без логина в адресе");}
}
Playlist parse_m3u(const std::string& body) {
    if(body.empty()||body.size()>max_playlist||body.find('\0')!=std::string::npos)throw std::invalid_argument("Плейлист должен быть до 1 МБ, UTF-8");
    std::string_view data(body);if(data.starts_with("\xEF\xBB\xBF"))data.remove_prefix(3);
    Playlist p;bool header=false,invalid_info=false;std::optional<TvChannel> next;std::set<std::string> seen;
    while(!data.empty()){
        auto end=data.find('\n');auto line=trim(std::string(data.substr(0,end)));if(end==std::string_view::npos)data={};else data.remove_prefix(end+1);
        if(line.empty())continue;
        if(!header){if(!line.starts_with("#EXTM3U")||(line.size()>7&&line[7]!=' '&&line[7]!='\t'))throw std::invalid_argument("Нужен расширенный M3U с заголовком EXTM3U");header=true;continue;}
        if(line.starts_with("#EXT-X-"))throw std::invalid_argument("Это HLS-поток, а не список каналов. Откройте его ссылку в плеере.");
        if(line.starts_with("#EXTINF:")){
            if(next||invalid_info)++p.skipped;
            next.reset();invalid_info=false;
            try{next=parse_info(line);}catch(...){invalid_info=true;}continue;
        }
        if(line[0]=='#')continue;
        if(!next||invalid_info){++p.skipped;next.reset();invalid_info=false;continue;}
        try {
            auto lower=ascii_lower(line);next->url=(lower.starts_with("udp://")||lower.starts_with("rtp://"))?parse_multicast_url(line).string():validate_stream_url(line);
            if(next->name.empty())next->name="Канал "+std::to_string(p.channels.size()+1);
            if(next->group.empty())next->group="Без группы";
            if(!seen.insert(next->url).second)++p.skipped;
            else {if(p.channels.size()>=max_channels)throw std::length_error("Предел 4096 каналов");p.channels.push_back(std::move(*next));}
        }catch(const std::length_error&){throw;}catch(...){++p.skipped;}
        next.reset();invalid_info=false;
    }
    if(next||invalid_info)++p.skipped;
    if(!header||p.channels.empty())throw std::invalid_argument("Нет поддерживаемых HTTP(S)-каналов");
    (void)channel_list_json(p.channels);
    return p;
}
Json channel_list_json(const std::vector<TvChannel>& channels) {
    if(channels.size()>max_channels)throw std::invalid_argument("Слишком много каналов");
    Json out=Json::array();std::set<std::string> seen;
    for(const auto& c:channels){auto lower=ascii_lower(c.url);auto u=(lower.starts_with("udp://")||lower.starts_with("rtp://"))?parse_multicast_url(c.url).string():validate_stream_url(c.url);if(!seen.insert(u).second)throw std::invalid_argument("Повтор канала");Json item={{"name",metadata(c.name)},{"group",metadata(c.group)},{"id",metadata(c.id)},{"url",u}};if(!c.catchup.empty()||!c.catchup_source.empty()||c.catchup_days){if(c.catchup_days>365)throw std::invalid_argument("Неверный срок архива");item["catchup"]=metadata(c.catchup,48);item["catchup_source"]=archive_template(c.catchup_source);item["catchup_days"]=c.catchup_days;}out.push_back(std::move(item));}
    if(out.dump().size()>max_json)throw std::invalid_argument("Защищённый список каналов превышает 1 МБ");
    return out;
}
std::vector<TvChannel> channel_list_from_json(const Json& value) {
    if(!value.is_array()||value.size()>max_channels)throw std::invalid_argument("Некорректный список каналов");
    std::vector<TvChannel> out;for(const auto& item:value){if(!item.is_object())throw std::invalid_argument("Некорректная запись канала");out.push_back({item.at("name").get<std::string>(),item.at("group").get<std::string>(),item.at("id").get<std::string>(),item.at("url").get<std::string>(),item.value("catchup",std::string{}),item.value("catchup_source",std::string{}),item.value("catchup_days",0u)});}
    (void)channel_list_json(out);return out;
}
}
