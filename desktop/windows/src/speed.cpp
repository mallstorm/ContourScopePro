#include "contour/speed.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
namespace contour {
namespace {
SpeedServer libre(std::string id,std::string provider,std::string place,std::string backend){return {std::move(id),std::move(provider),std::move(place),backend+"/empty.php",backend+"/garbage.php?ckSize=%d",backend+"/empty.php",SpeedFormat::mib_query};}
std::string validate_custom(const std::string& value){
    if(value.empty()||value.size()>512||value.find('#')!=std::string::npos||value.find('?')!=std::string::npos||value.find('%')!=std::string::npos)throw std::invalid_argument("Свой сервер: HTTPS URL без query, fragment или кодированных путей");
    auto u=Url::parse(value);if(!u.secure())throw std::invalid_argument("Свой сервер требует HTTPS");
    if(u.host=="onion"||u.host=="i2p"||u.host.ends_with(".onion")||u.host.ends_with(".i2p"))throw std::invalid_argument("Приватный домен не отправляется через обычный DNS");return u.string();
}
}
const std::vector<SpeedServer>& speed_servers(){
    static const std::vector<SpeedServer> all={
        {"cf","Cloudflare","Anycast","https://speed.cloudflare.com/__down?bytes=0","https://speed.cloudflare.com/__down?bytes=%d","https://speed.cloudflare.com/__up",SpeedFormat::bytes_query},
        libre("clouvider-ams","Clouvider","Амстердам","https://ams.speedtest.clouvider.net/backend"),
        libre("clouvider-lon","Clouvider","Лондон","https://lon.speedtest.clouvider.net/backend"),
        libre("clouvider-nyc","Clouvider","Нью-Йорк","https://nyc.speedtest.clouvider.net/backend"),
        libre("clouvider-atl","Clouvider","Атланта","https://atl.speedtest.clouvider.net/backend"),
        libre("clouvider-la","Clouvider","Лос-Анджелес","https://la.speedtest.clouvider.net/backend"),
        libre("sharktech-ams","Sharktech","Амстердам","https://amsspeed.sharktech.net/backend"),
        libre("sharktech-chi","Sharktech","Чикаго","https://chispeed.sharktech.net/backend"),
        libre("sharktech-den","Sharktech","Денвер","https://denspeed.sharktech.net/backend"),
        libre("sharktech-las","Sharktech","Лас-Вегас","https://lasspeed.sharktech.net/backend"),
        libre("sharktech-lax","Sharktech","Лос-Анджелес","https://laxspeed.sharktech.net/backend"),
        libre("cesnet-prg","CESNET","Прага","https://speedtest.cesnet.cz/backend"),
        libre("turris-prg","Turris","Прага","https://librespeed.turris.cz/backend"),
        libre("garr-roma","GARR","Рим","https://st-be-rm2.infra.garr.it"),
        libre("a573-tokyo","A573","Токио","https://librespeed.a573.net/backend"),
        {"selectel","Selectel","Россия","https://speedtest.selectel.ru/100MB","https://speedtest.selectel.ru/100MB","",SpeedFormat::fixed_file}
    };return all;
}
SpeedServer custom_speed_server(const std::string& download,const std::string& upload){auto down=validate_custom(download);return {"custom","Свой сервер",Url::parse(down).host,down,down,upload.empty()?"":validate_custom(upload),SpeedFormat::custom};}
std::string speed_download_url(const SpeedServer& s,std::size_t bytes){
    if(bytes==0||bytes>8*1024*1024)throw std::invalid_argument("Недопустимая порция данных");
    if(s.format==SpeedFormat::fixed_file||s.format==SpeedFormat::custom)return s.down;
    auto out=s.down;auto i=out.find("%d");if(i==std::string::npos)throw std::invalid_argument("Некорректный шаблон сервера");
    auto value=s.format==SpeedFormat::mib_query?(bytes+1048575)/1048576:bytes;out.replace(i,2,std::to_string(value));return out;
}
void validate_speed_settings(const SpeedSettings& s){
    if((!s.do_ping&&!s.do_down&&!s.do_up)||s.seconds<5||s.seconds>30||s.threads<1||s.threads>8||s.pings<3||s.pings>15||s.cap_mib<1||s.cap_mib>512||(s.unit!="mbps"&&s.unit!="mbs"&&s.unit!="kbps"))throw std::invalid_argument("Скорость: 5–30 с, 1–8 потоков, 3–15 HTTP-проб, 1–512 МиБ/фаза; выберите тест");
}
LatencyStats latency_stats(const std::vector<std::optional<double>>& samples){
    LatencyStats s;s.attempts=static_cast<unsigned>(samples.size());std::vector<double> valid;std::optional<double> previous;double jitter_sum=0;unsigned jitter_n=0;
    for(const auto& item:samples){if(item&&std::isfinite(*item)&&*item>=0){valid.push_back(*item);if(previous){jitter_sum+=std::abs(*item-*previous);++jitter_n;}previous=item;}else previous.reset();}
    s.count=static_cast<unsigned>(valid.size());if(s.attempts)s.missing_percent=100.0*(s.attempts-s.count)/s.attempts;
    if(!valid.empty()){std::sort(valid.begin(),valid.end());s.median_ms=valid.size()%2?valid[valid.size()/2]:(valid[valid.size()/2-1]+valid[valid.size()/2])/2;}
    if(jitter_n)s.jitter_ms=jitter_sum/jitter_n;return s;
}
std::uint64_t reserve_speed_bytes(std::atomic<std::uint64_t>& remaining,std::uint64_t requested){
    auto old=remaining.load();while(old){auto n=std::min(old,requested);if(remaining.compare_exchange_weak(old,old-n))return n;}return 0;
}
double speed_mbps(std::uint64_t bytes,double seconds){return seconds>0?static_cast<double>(bytes)*8.0/seconds/1000000.0:0;}
std::string speed_value(double mbps,const std::string& unit){double v=unit=="mbs"?mbps/8:unit=="kbps"?mbps*1000:mbps;char b[64]{};std::snprintf(b,sizeof b,v<10?"%.2f":v<100?"%.1f":"%.0f",v);return std::string(b)+(unit=="mbs"?" МБ/с":unit=="kbps"?" кбит/с":" Мбит/с");}
}
