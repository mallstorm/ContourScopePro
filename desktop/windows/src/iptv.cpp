#include "contour/iptv.hpp"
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
TvChannel parse_info(std::string line) {
    bool quoted=false;std::size_t comma=std::string::npos;for(std::size_t i=8;i<line.size();++i){if(line[i]=='"')quoted=!quoted;else if(!quoted&&line[i]==','){comma=i;break;}}
    if(comma==std::string::npos||quoted)throw std::invalid_argument("Неверный EXTINF");
    TvChannel c;c.name=metadata(line.substr(comma+1));auto attrs=line.substr(8,comma-8);
    // Read quoted attributes only. No arbitrary VLC options or HTTP headers.
    std::size_t pos=0;while(pos<attrs.size()){
        while(pos<attrs.size()&&std::isspace(static_cast<unsigned char>(attrs[pos])))++pos;
        auto start=pos;while(pos<attrs.size()&&!std::isspace(static_cast<unsigned char>(attrs[pos]))&&attrs[pos]!='=')++pos;
        auto key=attrs.substr(start,pos-start);if(pos==attrs.size())break;if(attrs[pos]!='=')continue;
        ++pos;if(pos>=attrs.size()||attrs[pos]!='"'){while(pos<attrs.size()&&!std::isspace(static_cast<unsigned char>(attrs[pos])))++pos;continue;}
        auto end=attrs.find('"',++pos);if(end==std::string::npos)throw std::invalid_argument("Неверный атрибут EXTINF");
        auto val=attrs.substr(pos,end-pos);pos=end+1;
        if(key=="tvg-id")c.id=metadata(val);else if(key=="group-title")c.group=metadata(val);else if(key=="tvg-name"&&c.name.empty())c.name=metadata(val);
    }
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
            next->url=validate_stream_url(line);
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
    for(const auto& c:channels){auto u=validate_stream_url(c.url);if(!seen.insert(u).second)throw std::invalid_argument("Повтор канала");out.push_back({{"name",metadata(c.name)},{"group",metadata(c.group)},{"id",metadata(c.id)},{"url",u}});}
    if(out.dump().size()>max_json)throw std::invalid_argument("Защищённый список каналов превышает 1 МБ");
    return out;
}
std::vector<TvChannel> channel_list_from_json(const Json& value) {
    if(!value.is_array()||value.size()>max_channels)throw std::invalid_argument("Некорректный список каналов");
    std::vector<TvChannel> out;for(const auto& item:value){if(!item.is_object())throw std::invalid_argument("Некорректная запись канала");out.push_back({item.at("name").get<std::string>(),item.at("group").get<std::string>(),item.at("id").get<std::string>(),item.at("url").get<std::string>()});}
    (void)channel_list_json(out);return out;
}
}
