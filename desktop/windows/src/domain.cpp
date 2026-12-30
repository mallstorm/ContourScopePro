#include "contour/domain.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>
namespace contour {
std::string trim(std::string v) {
    const auto first=v.find_first_not_of(" \r\n\t");
    if(first==std::string::npos) return {};
    return v.substr(first,v.find_last_not_of(" \r\n\t")-first+1);
}
static int integer(const std::string& s, int low, int high) {
    int v{}; auto [p,e]=std::from_chars(s.data(),s.data()+s.size(),v);
    if(e!=std::errc{} || p!=s.data()+s.size() || v<low || v>high) throw std::invalid_argument("Invalid integer: "+s);
    return v;
}
std::string utc_now() {
    const auto now=std::chrono::system_clock::now();
    const auto t=std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm,&t);
#else
    gmtime_r(&t,&tm);
#endif
    std::ostringstream s; s<<std::put_time(&tm,"%Y-%m-%dT%H:%M:%SZ"); return s.str();
}
Url Url::parse(const std::string& input) {
    auto v=trim(input);
    if(v.empty() || v.size()>4096 || std::any_of(v.begin(),v.end(),[](unsigned char c){return c<=32 || c==127 || c=='\\';}))
        throw std::invalid_argument("URL must be 1..4096 characters without whitespace or backslashes");
    const auto sep=v.find("://");
    if(sep==std::string::npos) throw std::invalid_argument("Use an explicit http:// or https:// URL");
    Url u; u.scheme=v.substr(0,sep);
    std::transform(u.scheme.begin(),u.scheme.end(),u.scheme.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(u.scheme!="http" && u.scheme!="https") throw std::invalid_argument("Only HTTP and HTTPS are supported here");
    const auto end=v.find_first_of("/?#",sep+3);
    const auto auth=v.substr(sep+3,end==std::string::npos?std::string::npos:end-sep-3);
    if(auth.empty() || auth.find('@')!=std::string::npos) throw std::invalid_argument("Empty host or credentials in URL");
    std::string port;
    if(auth[0]=='[') {
        const auto close=auth.find(']');
        if(close==std::string::npos) throw std::invalid_argument("Unclosed IPv6 literal");
        u.host=auth.substr(1,close-1);
        if(close+1<auth.size()) {
            if(auth[close+1]!=':') throw std::invalid_argument("Invalid authority");
            port=auth.substr(close+2);
            if(port.empty()) throw std::invalid_argument("Missing port");
        }
        (void)Subnet6::parse(u.host);
    } else {
        const auto colon=auth.find(':');
        u.host=auth.substr(0,colon);
        if(colon!=std::string::npos) {
            port=auth.substr(colon+1);
            if(port.empty() || port.find(':')!=std::string::npos) throw std::invalid_argument("Bracket IPv6 literals");
        }
        if(u.host.empty() || !std::all_of(u.host.begin(),u.host.end(),[](unsigned char c){return std::isalnum(c) || c=='.' || c=='-';}))
            throw std::invalid_argument("Use an ASCII hostname (IDN must use punycode)");
    }
    std::transform(u.host.begin(),u.host.end(),u.host.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    u.port=static_cast<unsigned short>(port.empty()?(u.secure()?443:80):integer(port,1,65535));
    u.path=end==std::string::npos?"/":v.substr(end);
    const auto fragment=u.path.find('#'); if(fragment!=std::string::npos) u.path.resize(fragment);
    if(u.path.empty() || u.path[0]=='?') u.path="/"+u.path;
    return u;
}
std::string Url::origin() const {
    return scheme+"://"+(host.find(':')!=std::string::npos?"["+host+"]":host)+
        ((port==(secure()?443:80))?"":":"+std::to_string(port));
}
std::string Url::string() const { return origin()+path; }
std::string redact_url(const std::string& value) {
    const auto sep=value.find("://");
    if(sep==std::string::npos) return value.size()>4096?"[oversized value]":value;
    auto clean=value;
    auto end=clean.find_first_of("/?#",sep+3);
    auto at=clean.find('@',sep+3);
    if(at!=std::string::npos && (end==std::string::npos || at<end)) clean.replace(sep+3,at-sep-2,"[redacted]@");
    auto query=clean.find_first_of("?#",sep+3);
    if(query!=std::string::npos) clean=clean.substr(0,query)+"?[redacted]";
    // A URL path can itself carry a credential. Exports retain only the origin.
    auto slash=clean.find('/',sep+3);
    if(slash!=std::string::npos) clean=clean.substr(0,slash)+"/[path redacted]";
    return clean;
}
std::string html_escape(const std::string& v) {
    std::string out;
    for(char c:v) switch(c) {case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;case '\'':out+="&#39;";break;default:out+=c;}
    return out;
}
PageStatus page_status(int c) {
    if(c>=200 && c<=299) return PageStatus::success;
    if(c>=300 && c<=399) return PageStatus::redirect;
    if(c==401 || c==403 || c==451) return PageStatus::access_denied;
    if(c==404 || c==410) return PageStatus::not_found;
    if(c==429) return PageStatus::rate_limited;
    if(c>=400 && c<=499) return PageStatus::client_error;
    if(c>=500 && c<=599) return PageStatus::server_error;
    return PageStatus::no_http;
}
std::string status_name(PageStatus s) {
    static const char* names[]={"success","redirect","access_denied","not_found","rate_limited","client_error","server_error",
        "unexpected_code","marker_not_found","no_content","no_http"};
    return names[static_cast<int>(s)];
}
SiteRule SiteRule::parse(std::string code,std::string marker) {
    code=trim(code); marker=trim(marker); SiteRule r;
    if(!code.empty()) {
        if(code.size()!=3 || !std::all_of(code.begin(),code.end(),[](char c){return c>='0'&&c<='9';}))
            throw std::invalid_argument("Expected code must be three ASCII digits in 200..299");
        r.expected_code=integer(code,200,299);
    }
    // Android measures UTF-16 code units; a stricter UTF-8 byte cap is reported in acceptance.
    if(marker.size()>160 || std::any_of(marker.begin(),marker.end(),[](unsigned char c){return c<32 || c==127;}))
        throw std::invalid_argument("Marker exceeds 160 UTF-8 bytes or contains controls");
    r.marker=marker; return r;
}
PageStatus SiteRule::evaluate(int code,const std::string& body,bool read) const {
    auto status=page_status(code); if(status!=PageStatus::success) return status;
    if(expected_code && code!=*expected_code) return PageStatus::unexpected_code;
    if(marker.empty()) return status;
    if(!read) return PageStatus::no_content;
    return body.find(marker)!=std::string::npos?status:PageStatus::marker_not_found;
}
std::uint32_t Subnet4::ip(const std::string& text) {
    std::uint32_t value=0; std::size_t pos=0;
    for(int i=0;i<4;++i) {
        auto end=text.find('.',pos);
        if((i<3 && end==std::string::npos)||(i==3&&end!=std::string::npos)) throw std::invalid_argument("Invalid IPv4");
        auto part=text.substr(pos,end==std::string::npos?end:end-pos);
        value=(value<<8)|static_cast<unsigned>(integer(part,0,255)); pos=end+1;
    }
    return value;
}
std::string Subnet4::text(std::uint32_t v) {
    return std::to_string(v>>24)+"."+std::to_string((v>>16)&255)+"."+std::to_string((v>>8)&255)+"."+std::to_string(v&255);
}
std::uint32_t Subnet4::mask() const {
    if(prefix<0 || prefix>32) throw std::invalid_argument("Prefix must be 0..32");
    return prefix==0?0:0xffffffffu<<(32-prefix);
}
static int mask_prefix(std::uint32_t mask) {
    const int p=std::popcount(mask);
    if(Subnet4{0,p}.mask()!=mask) throw std::invalid_argument("Non-contiguous mask");
    return p;
}
Subnet4 Subnet4::parse(std::string v) {
    v=trim(v); const auto end=v.find_first_of("/ \t");
    Subnet4 n{ip(v.substr(0,end)),32};
    if(end!=std::string::npos) {
        auto rest=trim(v.substr(end+1));
        if(rest.find_first_of("/ \t")!=std::string::npos) throw std::invalid_argument("Extra subnet fields");
        if(rest.find('.')!=std::string::npos) {
            const auto m=ip(rest);
            try { n.prefix=mask_prefix(m); } catch(const std::invalid_argument&) { n.prefix=mask_prefix(~m); }
        } else n.prefix=integer(rest,0,32);
    }
    return n;
}
std::string Subnet4::cidr() const { return text(network())+"/"+std::to_string(prefix); }
std::vector<Subnet4> Subnet4::split(int p,std::size_t limit) const {
    if(p<prefix||p>32||limit>1024) throw std::invalid_argument("Invalid split or limit");
    const auto count=std::min<std::uint64_t>(std::uint64_t{1}<<(p-prefix),limit);
    std::vector<Subnet4> out;
    for(std::uint64_t i=0;i<count;++i) out.push_back({static_cast<std::uint32_t>(network()+i*(std::uint64_t{1}<<(32-p))),p});
    return out;
}
std::vector<Allocation> vlsm(Subnet4 net,const std::vector<std::pair<std::string,int>>& needs) {
    if(needs.size()>1024) throw std::invalid_argument("VLSM limit 1024");
    std::vector<std::size_t> order(needs.size()); std::iota(order.begin(),order.end(),0);
    std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return needs[a].second>needs[b].second;});
    std::vector<Allocation> out(needs.size()); std::uint64_t cursor=net.network();
    for(auto i:order) {
        auto [name,needed]=needs[i]; if(needed<1) throw std::invalid_argument("Positive host count required");
        int p=30; while(p>0 && Subnet4{0,p}.usable()<static_cast<unsigned>(needed)) --p;
        p=std::max(p,net.prefix); const auto size=Subnet4{0,p}.total();
        const auto start=((cursor+size-1)/size)*size;
        out[i]={name,needed,{}};
        if(start+size-1<=net.broadcast() && Subnet4{0,p}.usable()>=static_cast<unsigned>(needed)) {
            out[i].network=Subnet4{static_cast<std::uint32_t>(start),p}; cursor=start+size;
        }
    }
    return out;
}
Subnet6 Subnet6::parse(std::string v) {
    v=trim(v); Subnet6 result; auto slash=v.find('/');
    result.prefix=slash==std::string::npos?128:integer(v.substr(slash+1),0,128);
    v=v.substr(0,slash);
    if(v.find(':')==std::string::npos || v.find('%')!=std::string::npos) throw std::invalid_argument("Invalid IPv6 literal");
    auto dbl=v.find("::"); if(dbl!=std::string::npos && v.find("::",dbl+2)!=std::string::npos) throw std::invalid_argument("Multiple ::");
    auto groups=[](std::string s) {
        std::vector<unsigned> out;
        if(s.empty()) return out;
        std::size_t start=0;
        while(start<s.size()) {
            auto end=s.find(':',start); auto t=s.substr(start,end==std::string::npos?end:end-start);
            if(t.empty()) throw std::invalid_argument("Empty IPv6 group");
            if(t.find('.')!=std::string::npos) {
                if(end!=std::string::npos) throw std::invalid_argument("Embedded IPv4 must be last");
                auto x=Subnet4::ip(t); out.push_back(x>>16);out.push_back(x&65535);
            } else {
                unsigned x{}; auto [p,e]=std::from_chars(t.data(),t.data()+t.size(),x,16);
                if(t.size()>4||e!=std::errc{}||p!=t.data()+t.size()) throw std::invalid_argument("Invalid IPv6 group");
                out.push_back(x);
            }
            if(end==std::string::npos) break; start=end+1;
            if(start==s.size()) throw std::invalid_argument("Trailing colon");
        }
        return out;
    };
    auto left=groups(v.substr(0,dbl)); auto right=dbl==std::string::npos?std::vector<unsigned>{}:groups(v.substr(dbl+2));
    if((dbl==std::string::npos&&left.size()!=8)||(dbl!=std::string::npos&&left.size()+right.size()>=8))
        throw std::invalid_argument("Invalid IPv6 length");
    std::vector<unsigned> all=left; if(dbl!=std::string::npos) all.resize(8-right.size(),0); all.insert(all.end(),right.begin(),right.end());
    for(std::size_t i=0;i<8;++i) {result.address[i*2]=static_cast<unsigned char>(all[i]>>8);result.address[i*2+1]=static_cast<unsigned char>(all[i]);}
    for(int i=0;i<16;++i) {
        int bits=std::clamp(result.prefix-i*8,0,8); auto mask=static_cast<unsigned char>(bits?255<<(8-bits):0);
        result.network[i]=result.address[i]&mask; result.last[i]=result.network[i]|static_cast<unsigned char>(~mask);
    }
    return result;
}
std::string Subnet6::text(const std::array<unsigned char,16>& a) {
    std::array<unsigned,8> g{}; for(int i=0;i<8;++i) g[i]=(a[i*2]<<8)|a[i*2+1];
    int best=-1,length=1;
    for(int i=0;i<8;) {if(g[i]) {++i;continue;}int j=i;while(j<8&&!g[j])++j;if(j-i>length){best=i;length=j-i;}i=j;}
    std::ostringstream out;
    for(int i=0;i<8;++i) {
        if(i==best) {out<<"::";i+=length-1;continue;}
        if(i>0&&i!=best+length) out<<':'; out<<std::hex<<g[i];
    }
    return out.str();
}
std::string Subnet6::count() const {
    std::string s="1"; for(int i=0;i<128-prefix;++i) {int carry=0;for(auto p=s.rbegin();p!=s.rend();++p){int n=(*p-'0')*2+carry;*p=char('0'+n%10);carry=n/10;}if(carry)s.insert(s.begin(),char('0'+carry));}return s;
}
DishAngles dish_angles(double lat,double lon,double orbital) {
    if(!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(orbital)||std::abs(lat)>90||std::abs(lon)>180||std::abs(orbital)>180)
        throw std::invalid_argument("Coordinates out of range");
    constexpr double pi=3.14159265358979323846;
    auto rad=[&](double x){return x*pi/180;};auto deg=[&](double x){return x*180/pi;};
    auto phi=rad(lat); auto d=rad(std::remainder(orbital-lon,360.0));
    constexpr double e2=6.69437999014e-3;
    auto radius=6378.137/std::sqrt(1-e2*std::pow(std::sin(phi),2));
    auto x=42164*std::cos(d)-radius*std::cos(phi),east=42164*std::sin(d),z=-radius*(1-e2)*std::sin(phi);
    auto north=-x*std::sin(phi)+z*std::cos(phi),up=x*std::cos(phi)+z*std::sin(phi),flat=std::hypot(east,north);
    DishAngles a; if(flat>=0.000001&&std::abs(lat)!=90) a.azimuth=std::fmod(deg(std::atan2(east,north))+360,360);
    a.elevation=deg(std::atan2(up,flat)); a.range_km=std::hypot(up,flat);
    if(std::hypot(std::sin(d)*std::cos(phi),std::sin(phi))>=1e-10) a.skew=std::fmod(deg(std::atan2(std::sin(d)*std::cos(phi),std::sin(phi)))+270,180)-90;
    return a;
}
std::string task_state_name(TaskState state) {
    static const char* names[]={"queued","running","completed","failed","cancelled","interrupted"};return names[static_cast<int>(state)];
}
TaskState task_state_from(const std::string& s) {
    for(int i=0;i<6;++i) if(task_state_name(static_cast<TaskState>(i))==s)return static_cast<TaskState>(i);
    throw std::invalid_argument("Invalid task state");
}
void to_json(Json& j,const Fact& f) {j={{"stage",f.stage},{"state",f.state},{"detail",f.detail},{"elapsed_ms",f.elapsed_ms}};}
void from_json(const Json& j,Fact& f) {j.at("stage").get_to(f.stage);j.at("state").get_to(f.state);j.at("detail").get_to(f.detail);j.at("elapsed_ms").get_to(f.elapsed_ms);}
void to_json(Json& j,const Report& r) {
    j={{"id",r.id},{"parent_id",r.parent_id},{"batch_index",r.batch_index},{"units_done",r.units_done},{"units_total",r.units_total},{"source_key",r.source_key},{"title",r.title},{"target",r.target},{"started",r.started},{"finished",r.finished},{"route",r.route},{"dns",r.dns},
        {"interface",r.interface_name},{"state",task_state_name(r.state)},{"result",r.result},{"facts",r.facts}};
}
void from_json(const Json& j,Report& r) {
    j.at("id").get_to(r.id);r.parent_id=j.value("parent_id",std::int64_t{0});r.batch_index=j.value("batch_index",std::size_t{0});r.units_done=j.value("units_done",std::size_t{0});r.units_total=j.value("units_total",std::size_t{0});r.source_key=j.value("source_key",std::string{});j.at("title").get_to(r.title);j.at("target").get_to(r.target);j.at("started").get_to(r.started);
    j.at("finished").get_to(r.finished);j.at("route").get_to(r.route);j.at("dns").get_to(r.dns);j.at("interface").get_to(r.interface_name);
    r.state=task_state_from(j.at("state").get<std::string>());j.at("result").get_to(r.result);j.at("facts").get_to(r.facts);
}

bool stop_matching_job(const TaskRunIdentity& live,const TaskRunIdentity& requested,std::stop_source source) noexcept{
    return live.generation&&live.generation==requested.generation&&live.kind==requested.kind&&!live.key.empty()&&live.key==requested.key&&source.stop_possible()&&source.request_stop();
}
bool stop_matching_operation(std::stop_token expected,std::stop_source live) noexcept{
    return expected.stop_possible()&&live.stop_possible()&&expected==live.get_token()&&live.request_stop();
}
bool operation_completion_current(std::stop_token expected,std::stop_token live) noexcept{
    return expected.stop_possible()&&live.stop_possible()&&expected==live&&!live.stop_requested();
}
TaskReplay task_replay(const Report& report){
    if(report.id<=0||report.parent_id||report.state==TaskState::running||report.state==TaskState::queued||report.result=="imported_history")return {};
    if(report.title=="Локальная диагностика"&&report.target=="local://adapters")return {TaskReplayKind::local,{}};
    const auto kind=report.title=="Диагностика блокировок"?TaskReplayKind::blocking:report.title=="Проверка сайта"?TaskReplayKind::site:TaskReplayKind::unsupported;
    if(kind==TaskReplayKind::unsupported)return {};
    try{const auto sep=report.target.find("://");if(sep==std::string::npos)return {};const auto end=report.target.find_first_of("/?#",sep+3);const auto url=Url::parse(report.target.substr(0,end));auto host=url.host;if(host.ends_with("."))host.pop_back();if(host=="onion"||host=="i2p"||host.ends_with(".onion")||host.ends_with(".i2p"))return {};return {kind,url.origin()};}catch(...){return {};}
}
std::array<DiagnosticTiming,5> diagnostic_timings(const Report& report){
    std::array<DiagnosticTiming,5> out={{{"DNS","DNS (резолвер)"},{"TCP","TCP (отдельный probe)"},{"TLS","HTTPS send (TLS + запрос)"},{"HTTP","HTTP (ответ / ошибка запроса)"},{"TLS/HTTP","TLS/HTTP (смешанная ошибка)"}}};
    if(report.result=="imported_history")return out;
    for(const auto& fact:report.facts){auto it=std::find_if(out.begin(),out.end(),[&](const auto& timing){return timing.stage==fact.stage;});if(it==out.end()||fact.elapsed_ms<0||fact.elapsed_ms>120000)continue;
        const bool failed=fact.state=="error"||fact.state=="timeout";
        const bool measured=failed||(fact.stage=="HTTP"?fact.state=="response":fact.stage=="TLS/HTTP"?false:fact.state=="ok");
        if(!measured||it->samples>=32)continue;
        ++it->samples;if(failed)++it->failed;it->elapsed_ms+=fact.elapsed_ms;
    }
    return out;
}
std::string blocking_conclusion(const Report& report){
    if(report.state==TaskState::cancelled||report.state==TaskState::interrupted)return "Проверка остановлена. Данных недостаточно для вывода.";
    const auto failed=[&](const char* stage){return std::find_if(report.facts.begin(),report.facts.end(),[&](const Fact& f){return f.stage==stage&&(f.state=="error"||f.state=="timeout");});};
    if(failed("DNS")!=report.facts.end()){
        if(std::any_of(report.facts.begin(),report.facts.end(),[](const Fact& f){return f.stage=="DNS Reference"&&f.state=="answered";}))return "Windows DNS не получил адрес, а проверочный Cloudflare DoH ответил. Обнаружено расхождение DNS-механизмов; возможна локальная фильтрация или сбой резолвера, но причина не доказана.";
        return "Не получен адрес DNS. Возможны сбой резолвера, ошибка домена или DNS-фильтрация. Это не доказательство блокировки.";
    }
    if(failed("TCP")!=report.facts.end())return "DNS ответил, но TCP-соединение не установилось. Возможны фильтрация IP/порта, проблема маршрута или недоступность сервера. ICMP не заменяет TCP.";
    if(auto tls=failed("TLS/HTTP");tls!=report.facts.end()){
        if(tls->detail.find("certificate")!=std::string::npos)return "TCP доступен, но HTTPS не прошёл проверку сертификата/TLS. Проверьте время, сертификат, перехват трафика и прокси. Виновник не установлен.";
        return "TCP доступен, но отправить HTTPS-запрос не удалось. Возможны сбой TLS/SNI, DPI, промежуточного узла или сервера; причина не доказана.";
    }
    if(failed("HTTP")!=report.facts.end())return "Запрос не получил HTTP-ответ. Если этап TLS пройден, TLS-соединение было установлено, а ответа не дождались. Возможны фильтрация или сбой сервера.";
    if(failed("Body")!=report.facts.end())return "HTTP-ответ получен, но передача тела прервана. Возможны сетевой сбой, ограничение передачи или удалённая ошибка; это не доказательство DPI.";
    if(report.result=="access_denied")return "Сайт ответил отказом в доступе (401, 403 или 451). DNS и TCP работают; ограничение может быть на стороне сайта, сервера-посредника или политики доступа.";
    if(report.result=="rate_limited")return "Сайт ответил HTTP 429: ограничение частоты запросов. Это не свидетельство сетевой блокировки.";
    if(report.result=="not_found")return "Сервер ответил: страница не найдена. Проверьте адрес, каталог или доступ к конкретному ресурсу.";
    if(report.result=="server_error")return "Получен HTTP 5xx: сбой сервера или промежуточного узла. Соединение установлено, блокировка провайдером не доказана.";
    if(report.result=="redirect")return "Получено перенаправление. Проверка другого домена требует отдельной цели; доступ к конечному ресурсу не подтверждён.";
    if(report.result=="success")return "Ресурс ответил корректным HTTP 2xx. Проверка не гарантирует вход в аккаунт, работу видео, звонков или всех доменов приложения.";
    return "Измерение не дало однозначного результата. Сравните те же этапы на другой сети или после ручного переключения маршрута.";
}

std::string report_text(const Report& r,bool redact) {
    std::ostringstream s;
    s<<r.title<<"\r\n"<<(redact?(r.title=="Поиск IP / ASN"&&!r.target.starts_with("AS")?"[IP target redacted]":redact_url(r.target)):r.target)<<"\r\n"<<r.started<<" — "<<r.finished<<"\r\n"
        <<(r.units_total?("Progress: "+std::to_string(r.units_done)+"/"+std::to_string(r.units_total)+"\r\n"):std::string{})<<"State: "<<task_state_name(r.state)<<" / "<<r.result<<"\r\nRoute: "<<r.route<<"\r\nDNS: "<<(redact?"[local context redacted]":r.dns)
        <<"\r\nInterface: "<<(redact?"[local context redacted]":r.interface_name)<<"\r\n\r\n";
    for(auto& f:r.facts) s<<f.stage<<" ["<<f.state<<"] "<<f.elapsed_ms<<" ms\r\n"
        <<(redact?(f.stage=="DNS"||f.stage=="Adapter"||f.stage=="WLAN"||f.stage=="TCP"||f.stage=="Connection"||f.stage=="Ping"||f.stage=="Trace"||f.stage=="External IP"||f.stage=="Neighbor"?"[local endpoint redacted]":f.detail):f.detail)<<"\r\n\r\n";
    s<<"A server response is not proof of login, calls, QUIC or service functionality. No attribution of blocking is inferred.\r\n"; return s.str();
}
std::string report_html(const Report& r) {
    return "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'\"><title>Contour report</title><style>body{font:16px system-ui;max-width:70em;margin:2em auto;padding:1em}pre{white-space:pre-wrap;overflow-wrap:anywhere}</style><h1>Contour Scope Pro</h1><pre>"+html_escape(report_text(r,true))+"</pre></html>";
}
ImportPreview preview_android_backup(const std::string& bytes) {
    if(bytes.size()>64u*1024u*1024u) throw std::invalid_argument("Backup limit: 64 MiB");
    std::size_t depth=0,nodes=0;
    auto callback=[&](int d,Json::parse_event_t event,const Json& value) {
        depth=std::max(depth,static_cast<std::size_t>(std::max(d,0)));
        if(depth>64)throw std::invalid_argument("Backup nesting limit: 64");
        if(++nodes>500000)throw std::invalid_argument("Backup structure budget exceeded");
        if((event==Json::parse_event_t::key||event==Json::parse_event_t::value)&&value.is_string()&&value.get_ref<const std::string&>().size()>1024u*1024u)throw std::invalid_argument("Backup string limit: 1 MiB");
        return true;};
    auto j=Json::parse(bytes,callback);
    if(!j.is_object() || j.value("format",std::string{})!="ContourScopeProBackup" || !j.contains("schemaVersion") || !j["schemaVersion"].is_number_integer() || j["schemaVersion"]!=14)
        throw std::invalid_argument("Expected Android ContourScopeProBackup schema 14");
    ImportPreview p; p.schema=14; p.payload=j;
    for(auto section:{"database","tv","field","preferences"}) {
        if(j.contains(section) && !j[section].is_object()) throw std::invalid_argument(std::string("Section must be an object: ")+section);
        if(j.contains(section)) for(auto it=j[section].begin();it!=j[section].end();++it) {
            if(it.key().size()>256) throw std::invalid_argument("Oversized section name");
            if(it.value().is_array()&&it.value().size()>100000) throw std::invalid_argument("Section item limit: 100000");
            if(std::string(section)=="database") {
                const std::vector<std::string> arrays={"projects","audits","scans","iptvHistory","connectionProfiles","connectionEvents","inventorySnapshots","inventoryAliases","hostsProfiles","routerLeaseLinks"};
                if(std::find(arrays.begin(),arrays.end(),it.key())!=arrays.end()) {
                    if(!it.value().is_array())throw std::invalid_argument("Database row container must be an array: "+it.key());
                    for(const auto& row:it.value()) {
                        if(!row.is_object())throw std::invalid_argument("Database rows must be objects");
                        auto nested=it.key()=="hostsProfiles"?"entries":it.key()=="inventorySnapshots"?"devices":it.key()=="scans"?"openResults":"";
                        if(*nested&&row.contains(nested)) {if(!row[nested].is_array())throw std::invalid_argument("Nested rows must be an array");for(const auto& child:row[nested])if(!child.is_object())throw std::invalid_argument("Nested rows must be objects");}
                    }
                }
            }
            p.sections.emplace_back(std::string(section)+"/"+it.key(),it.value().is_structured()?it.value().size():1);
        }
    }
    if(j.value("secretsIncluded",false)) p.warnings.push_back("Backup claims to include secrets; restore is blocked");
    p.warnings.push_back("Preview only. No profiles, routes or Android package mappings are activated.");
    return p;
}
std::string tool_page(const std::string& id){
    if(id=="profile-scan")return id;
    if(id=="crawl")return "seo";
    if(id=="metrics")return "search-metrics";
    if(id=="ipdb")return "dbip";
    if(id=="sources")return "tool:channels";
    if(id=="streamcheck")return "stream-check";
    if(id=="tvlan")return "tv-multicast";
    if(id=="tvmask")return "media-mask";
    return "tool:"+id;
}
std::string tool_state_label(const std::string& state){
    return state=="available"?"Доступно":state=="partial"?"Частично":state=="unavailable"?"Недоступно":"Неизвестно";
}
const std::vector<Tool>& tools() {
    static const std::vector<Tool> t={
        {"audit","Быстрый аудит","Сайты и SEO","Анализ","available","Проверка доступности и ограниченный SEO-обход: robots.txt, метатеги, заголовки, ссылки и дубли; метрики PageSpeed, Search Console, Вебмастер и мониторинг в трее."},
        {"crawl","Полный обход сайта","Сайты и SEO","Анализ","partial","Ограниченный статический обход до 100 страниц, robots.txt, Sitemap, ссылки и метатеги; без JavaScript."},
        {"metrics","Метрики поиска","Сайты и SEO","Анализ","partial","Google PageSpeed, Search Console и Яндекс Вебмастер; для закрытых данных нужен ваш API-ключ или OAuth-токен."},
        {"batch","Проверка списка сайтов","Сайты и SEO","Анализ","partial","До 32 локальных URL 127.0.0.0/8 или ::1; последовательный режим"},
        {"ipsearch","Поиск IP / ASN","IP и подсети","Сеть","partial","IANA RDAP, IP и ASN по региональным реестрам; дополнительный BGP RIPEstat"},
        {"subnets","Калькулятор подсетей","IP и подсети","Сеть","available","IPv4 / IPv6, маски, VLSM"},
        {"myip","Мой адрес","IP и подсети","Сеть","partial","Локальные адреса и внешний IP текущего маршрута; без скрытого обхода VPN"},
        {"ipdb","База адресов DB-IP","IP и подсети","Анализ","partial","DB-IP Lite: отдельные City/ASN базы, CSV/GZIP, явное HTTPS-обновление, офлайн IP/место/провайдер; лицензия CC BY 4.0."},
        {"devices","Устройства","Моя сеть","Сеть","partial","ARP/ND-кэш и явное обнаружение собственной IPv4 LAN; физический стенд требуется"},
        {"scanner","Сканер портов","Моя сеть","Сеть","partial","Один разрешённый локальный IP, до 64 TCP-портов, без внешних диапазонов"},
        {"connections","Подключения","Моя сеть","Сеть","partial","Встроенные SSH/SFTP, FTP/FTPS, WebDAV, SMB3, RDP, VNC, SNMP, MQTT, Telnet, DLNA и ONVIF. Реальное оборудование проверяется отдельно."},
        {"radio","Радиомонитор","Моя сеть","Сеть","available","Фактические WWAN-профили и шкала Windows; соседние соты требуют доступа оператора"},
        {"survey","Карта покрытия","Моя сеть","Сеть","available","Импорт Android CSV/KML/CLF и локальная схема измерений"},
        {"wifi","Wi-Fi диагностика","Моя сеть","Сеть","partial","Активное WLAN-сканирование, частота, канал, RSSI, защита, история замеров. Требуется Wi-Fi адаптер."},
        {"speed","Скорость сети","Моя сеть","Сеть","available","HTTP-задержка, джиттер, скачивание и отдача, 16 серверов и свой HTTPS, ограничение payload"},
        {"external","Доступ извне","Моя сеть","Сеть","partial","TCP-проверка своего сервиса с текущей сети, история; внешний независимый источник не подтверждён"},
        {"routers","Роутеры","Моя сеть","Сеть","partial","RouterOS REST / OpenWrt ubus: HTTPS, чтение системы, интерфейсов и DHCP, снимки и изменения. Реальное оборудование проверяется отдельно."},
        {"satellite","Спутниковая антенна","Телевидение","ТВ","available","WGS84, справочник DVB и датчики Windows; без RF-измерений"},
        {"channels","Каналы","Телевидение","ТВ","partial","M3U, XMLTV, встроенный плеер, проверка, архив при поддержке источника и запись. Кодеки и звук зависят от Windows."},
        {"sources","Источники","Телевидение","ТВ","available","Импорт M3U и XMLTV из файла или по HTTPS, защищённое хранение, обновление EPG."},
        {"streamcheck","Проверка потоков","Телевидение","ТВ","available","HTTP(S), HLS и MPEG-TS: реальный ограниченный медиасэмпл; успешная проверка не гарантирует декодирование."},
        {"tvlan","ТВ в локальной сети","Телевидение","ТВ","partial","UDP/RTP multicast на выбранном интерфейсе, udpxy для плеера; требуется собственный LAN."},
        {"tvmask","Поиск по маске","Телевидение","ТВ","partial","Шаблоны URL (%d, варианты, channel_name) в одном разрешённом HTTP(S) origin; до 32 кандидатов и фильтр названий * / ?."},
        {"smartdns","Smart DNS","Защита и доступ","Защита и доступ","partial","Реестр GitHub, диагностические DoH/DoT/DoQ A/AAAA, отдельные непересекающиеся доменные зоны DoH в туннеле."},
        {"blocking","Диагностика блокировок","Защита и доступ","Защита и доступ","available","DNS / TCP / TLS / HTTP, ICMP IPv4/IPv6, трассировка и сравнение; стенд Windows подтверждён"},
        {"dpi","Локальный шлюз DPI","Защита и доступ","Защита и доступ","partial","Нативный ByeDPI SOCKS5, 9 профилей, подбор по цели и TCP-карточки; проверка публичных сервисов нужна на вашей сети"},
        {"anon","Веб / Tor / I2P","Защита и доступ","Защита и доступ","partial","Нативные Tor/I2P и приватная навигация WebView2 проверены на стенде; публичные сети отдельно"},
        {"keys","Маршрутизация","Защита и доступ","Защита и доступ","partial","Wintun, EXE/доменные карточки, системный DNS и откат проверены на стенде; реальный ПК требует проверки"}
    }; return t;
}
}
