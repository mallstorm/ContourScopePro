#include "contour/site_watch.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
bool hash_ok(const std::string& s){return s.empty()||(s.size()==64&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}));}
bool status_ok(PageStatus s){return static_cast<int>(s)>=0&&static_cast<int>(s)<=static_cast<int>(PageStatus::no_http);}
PageStatus status_from(const std::string& value){for(int n=0;n<=static_cast<int>(PageStatus::no_http);++n){auto s=static_cast<PageStatus>(n);if(status_name(s)==value)return s;}throw std::invalid_argument("Неизвестный статус наблюдения");}
void check_sample(const WatchSample& s){
    if(s.time<0||s.time>4102444800LL||s.http_code<0||s.http_code>599||(s.http_code>0&&s.http_code<100)||s.elapsed_ms<0||s.elapsed_ms>120000||!status_ok(s.verdict)||!hash_ok(s.content_hash)||s.detail.size()>256||(s.expected_code&&(*s.expected_code<200||*s.expected_code>299))||(s.cert_days&&(*s.cert_days<0||*s.cert_days>36500)))throw std::invalid_argument("Повреждённая запись мониторинга");
    if(s.verdict==PageStatus::success&&(s.http_code<200||s.http_code>299))throw std::invalid_argument("Недопустимый результат мониторинга");
}
void check_watch(const SiteWatch& w){
    if(validate_watch_target(w.target)!=w.target||!valid_watch_interval(w.interval_minutes)||w.last_attempt<0||w.last_attempt>4102444800LL||w.last_cert_alert_day< -1||w.last_cert_alert_day>50000||!hash_ok(w.last_content_hash)||w.history.size()>60)throw std::invalid_argument("Некорректная запись наблюдения");
    (void)SiteRule::parse(w.rule.expected_code?std::to_string(*w.rule.expected_code):"",w.rule.marker);
    for(const auto& s:w.history)check_sample(s);
}
Json sample_json(const WatchSample& s){check_sample(s);return {{"time",s.time},{"code",s.http_code},{"verdict",status_name(s.verdict)},{"ms",s.elapsed_ms},{"cert",s.cert_days?Json(*s.cert_days):Json(nullptr)},{"hash",s.content_hash},{"detail",s.detail},{"expected",s.expected_code?Json(*s.expected_code):Json(nullptr)}};}
WatchSample sample_from(const Json& j){WatchSample s;s.time=j.at("time").get<std::int64_t>();s.http_code=j.at("code").get<int>();s.verdict=status_from(j.at("verdict").get<std::string>());s.elapsed_ms=j.at("ms").get<std::int64_t>();if(!j.at("cert").is_null())s.cert_days=j.at("cert").get<int>();s.content_hash=j.at("hash").get<std::string>();s.detail=j.at("detail").get<std::string>();if(j.contains("expected")&&!j.at("expected").is_null())s.expected_code=j.at("expected").get<int>();check_sample(s);return s;}
}
std::string validate_watch_target(const std::string& raw){
    auto value=trim(raw);if(value.empty()||value.size()>512||value.find('?')!=std::string::npos||value.find('#')!=std::string::npos||value.find('%')!=std::string::npos)throw std::invalid_argument("Мониторинг: HTTP(S) до 512 символов, без query, fragment и кодированных путей");
    if(value.find("://")==std::string::npos)value="https://"+value;
    auto url=Url::parse(value);if(url.host=="onion"||url.host=="i2p"||url.host.ends_with(".onion")||url.host.ends_with(".i2p"))throw std::invalid_argument("Приватный адрес не направляется в обычный мониторинг");
    return url.string();
}
bool same_watch_configuration(const SiteWatch& a,const SiteWatch& b) noexcept{return a.target==b.target&&a.rule.expected_code==b.rule.expected_code&&a.rule.marker==b.rule.marker&&a.interval_minutes==b.interval_minutes&&a.enabled==b.enabled&&a.watch_content==b.watch_content;}
bool valid_watch_interval(int n){return n==15||n==60||n==360||n==720||n==1440;}
std::int64_t watch_now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
Json site_watches_json(const std::vector<SiteWatch>& watches){
    if(watches.size()>32)throw std::invalid_argument("Не более 32 сайтов");Json a=Json::array();std::set<std::string> seen;
    for(const auto& w:watches){check_watch(w);if(!seen.insert(w.target).second)throw std::invalid_argument("Повтор сайта");Json entries=Json::array();for(const auto& s:w.history)entries.push_back(sample_json(s));a.push_back({{"target",w.target},{"code",w.rule.expected_code?Json(*w.rule.expected_code):Json(nullptr)},{"marker",w.rule.marker},{"interval",w.interval_minutes},{"enabled",w.enabled},{"watch_content",w.watch_content},{"reset_baseline",w.reset_baseline},{"last_attempt",w.last_attempt},{"last_cert_alert_day",w.last_cert_alert_day},{"last_hash",w.last_content_hash},{"history",entries}});}
    // DPAPI setting has the same 1 MiB physical limit. Fail before replacing.
    if(a.dump().size()>1024*1024)throw std::invalid_argument("История наблюдения превышает предел");return a;
}
std::vector<SiteWatch> site_watches_from_json(const Json& a){
    if(!a.is_array()||a.size()>32)throw std::invalid_argument("Некорректный список наблюдения");std::set<std::string> seen;std::vector<SiteWatch> out;
    for(const auto& j:a){SiteWatch w;w.target=j.at("target").get<std::string>();w.rule=SiteRule::parse(j.at("code").is_null()?"":std::to_string(j.at("code").get<int>()),j.at("marker").get<std::string>());w.interval_minutes=j.at("interval").get<int>();w.enabled=j.at("enabled").get<bool>();w.watch_content=j.at("watch_content").get<bool>();w.reset_baseline=j.value("reset_baseline",false);w.last_attempt=j.at("last_attempt").get<std::int64_t>();w.last_cert_alert_day=j.at("last_cert_alert_day").get<std::int64_t>();w.last_content_hash=j.at("last_hash").get<std::string>();auto& a2=j.at("history");if(!a2.is_array()||a2.size()>60)throw std::invalid_argument("Некорректная история");for(const auto& item:a2)w.history.push_back(sample_from(item));check_watch(w);if(!seen.insert(w.target).second)throw std::invalid_argument("Повтор сайта");out.push_back(std::move(w));}return out;
}
std::optional<std::size_t> next_site_watch(const std::vector<SiteWatch>& watches,std::int64_t now){
    std::optional<std::size_t> best;for(std::size_t i=0;i<watches.size();++i){auto& w=watches[i];if(!w.enabled||!valid_watch_interval(w.interval_minutes))continue;
        // On a severe wall-clock rewind, run one fresh attempt and reset the baseline.
        auto delta=now-w.last_attempt;if(w.last_attempt!=0&&delta<w.interval_minutes*60LL&&delta>=-86400)continue;
        if(!best||w.last_attempt<watches[*best].last_attempt)best=i;
    }return best;
}
std::vector<WatchNotice> record_watch_sample(SiteWatch& w,const WatchSample& s){
    check_watch(w);check_sample(s);std::vector<WatchNotice> notices;
    const auto previous=(w.history.empty()||w.reset_baseline)?std::optional<PageStatus>{}:std::optional<PageStatus>{w.history.front().verdict};
    if((!previous||*previous!=s.verdict)&&s.verdict!=PageStatus::success)notices.push_back(WatchNotice::unavailable);
    else if(previous&&*previous!=PageStatus::success&&s.verdict==PageStatus::success)notices.push_back(WatchNotice::recovered);
    if(s.cert_days&&*s.cert_days<=14&&w.last_cert_alert_day!=s.time/86400){w.last_cert_alert_day=s.time/86400;notices.push_back(WatchNotice::certificate);}
    if(w.watch_content&&s.verdict==PageStatus::success&&!s.content_hash.empty()){
        if(!w.last_content_hash.empty()&&w.last_content_hash!=s.content_hash)notices.push_back(WatchNotice::content_changed);w.last_content_hash=s.content_hash;
    }
    w.reset_baseline=false;w.history.insert(w.history.begin(),s);if(w.history.size()>60)w.history.resize(60);
    return notices;
}
std::string watch_status_label(PageStatus s){switch(s){
case PageStatus::success:return "Доступен";case PageStatus::redirect:return "Перенаправление";case PageStatus::access_denied:return "Доступ ограничен";case PageStatus::not_found:return "Не найден";case PageStatus::rate_limited:return "Лимит запросов";case PageStatus::client_error:return "Ошибка запроса";case PageStatus::server_error:return "Ошибка сервера";case PageStatus::unexpected_code:return "Неожиданный HTTP-код";case PageStatus::marker_not_found:return "Метка не найдена";case PageStatus::no_content:return "Тело не подтверждено";case PageStatus::no_http:return "Нет HTTP-ответа";}return "Неизвестно";}
}
