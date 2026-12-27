#include "contour/search_metrics.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <stdexcept>
namespace contour {
namespace {
bool pagespeed(SearchMetricKind k){return k==SearchMetricKind::pagespeed_mobile||k==SearchMetricKind::pagespeed_desktop;}
bool public_domain(std::string_view domain){
    if(domain.size()>253||domain.empty()||domain.find('.')==std::string_view::npos||domain.ends_with(".")||domain.starts_with("."))return false;
    auto lower=std::string(domain);std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    for(const char* suffix:{".localhost",".local",".internal",".home",".lan",".invalid",".test",".onion",".i2p"})if(lower.ends_with(suffix))return false;
    std::size_t start=0;while(start<domain.size()){
        auto end=domain.find('.',start);if(end==std::string_view::npos)end=domain.size();
        auto label=domain.substr(start,end-start);if(label.empty()||label.size()>63||label.front()=='-'||label.back()=='-'||!std::all_of(label.begin(),label.end(),[](char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-';}))return false;start=end+1;
    }
    auto tld=lower.substr(lower.find_last_of('.')+1);return std::any_of(tld.begin(),tld.end(),[](char c){return c>='a'&&c<='z';});
}
std::string lower(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;}
const Json& child(const Json& v,const char* key){static const Json absent;auto it=v.is_object()?v.find(key):v.end();return it==v.end()?absent:*it;}
std::optional<double> number(const Json& j,double minimum,double maximum){if(!j.is_number())return {};auto n=j.get<double>();if(!std::isfinite(n)||n<minimum||n>maximum)return {};return n;}
std::optional<std::int64_t> integer(const Json& j){if(!j.is_number_integer())return {};try{if(j.is_number_unsigned()&&j.get<std::uint64_t>()>static_cast<std::uint64_t>(INT64_MAX))return {};auto n=j.get<std::int64_t>();if(n<0)return {};return n;}catch(...){return {};}}
std::string decimal(double value,int digits=1){char b[64]{};std::snprintf(b,sizeof b,"%.*f",digits,value);return b;}
std::string date(std::chrono::sys_days d){std::chrono::year_month_day ymd{d};char b[24]{};std::snprintf(b,sizeof b,"%04d-%02u-%02u",int(ymd.year()),unsigned(ymd.month()),unsigned(ymd.day()));return b;}
bool is_date(std::string_view s){
    if(s.size()<10||s[4]!='-'||s[7]!='-')return false;
    for(unsigned i:{0u,1u,2u,3u,5u,6u,8u,9u})if(s[i]<'0'||s[i]>'9')return false;
    auto val=[&](std::size_t i){return unsigned(s[i]-'0')*10+unsigned(s[i+1]-'0');};auto y=val(0)*100+val(2);
    return std::chrono::year_month_day{std::chrono::year(int(y)),std::chrono::month(val(5)),std::chrono::day(val(8))}.ok();
}
std::string status_message(int status){if(status==401||status==403)return "HTTP "+std::to_string(status)+": проверьте права, срок и область действия ключа/токена";if(status==429)return "HTTP 429: лимит сервиса; повторите позже";if(status>=300&&status<400)return "HTTP "+std::to_string(status)+": перенаправление отклонено";return "HTTP "+std::to_string(status)+": сервис не вернул данные";}
bool endpoint_path(std::string_view path,std::string_view prefix,std::string_view suffix){return path.starts_with(prefix)&&path.ends_with(suffix)&&path.size()>prefix.size()+suffix.size()&&path.substr(prefix.size(),path.size()-prefix.size()-suffix.size()).find('/')==std::string_view::npos;}
}
std::string metric_kind_name(SearchMetricKind k){switch(k){case SearchMetricKind::pagespeed_mobile:return "PageSpeed · мобильный";case SearchMetricKind::pagespeed_desktop:return "PageSpeed · десктоп";case SearchMetricKind::search_console:return "Google Search Console";case SearchMetricKind::yandex:return "Яндекс Вебмастер";}throw std::invalid_argument("Неизвестный источник");}
std::string validate_metric_target(SearchMetricKind k,const std::string& raw){
    auto target=trim(raw);if(target.size()>700||target.empty())throw std::invalid_argument("Укажите публичный сайт (до 700 символов)");
    if(k==SearchMetricKind::search_console&&target.starts_with("sc-domain:")){
        auto domain=lower(target.substr(10));if(!public_domain(domain))throw std::invalid_argument("Нужен подтверждённый публичный домен sc-domain:example.com");return "sc-domain:"+domain;
    }
    if(target.find("://")==std::string::npos)target="https://"+target;
    if(target.find('?')!=std::string::npos||target.find('#')!=std::string::npos||target.find('%')!=std::string::npos)throw std::invalid_argument("Для внешнего API не передавайте параметры, fragment или кодированные пути");
    auto url=Url::parse(target);if(!public_domain(url.host))throw std::invalid_argument("Только публичное DNS-имя сайта, не IP или локальный адрес");
    if(url.port!=(url.secure()?443:80))throw std::invalid_argument("Для метрик допустимы стандартные HTTP/HTTPS порты");
    if(k==SearchMetricKind::yandex)return url.origin()+"/";
    return url.string();
}
void validate_metric_secret(SearchMetricKind k,std::string_view secret){
    if(secret.empty()){if(pagespeed(k))return;throw std::invalid_argument("Нужен OAuth-токен с правами чтения");}
    if(secret.size()>4096||!std::all_of(secret.begin(),secret.end(),[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~';}))throw std::invalid_argument("Недопустимый формат ключа/токена");
}
std::string metric_percent_encode(std::string_view input){static constexpr char hex[]="0123456789ABCDEF";std::string out;for(unsigned char c:input){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=static_cast<char>(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}return out;}
bool valid_metric_request(const MetricRequest& r){
    if(!r.endpoint.secure()||r.endpoint.port!=443||r.endpoint.path.size()>4096||r.body.size()>4096)return false;
    auto& h=r.endpoint.host;auto& p=r.endpoint.path;
    if(h=="www.googleapis.com"&&r.method=="GET"&&p.starts_with("/pagespeedonline/v5/runPagespeed?url=")&&r.body.empty()&&r.credential_header=="x-goog-api-key")return true;
    if(h=="www.googleapis.com"&&r.method=="POST"&&endpoint_path(p,"/webmasters/v3/sites/","/searchAnalytics/query")&&r.credential_header=="Bearer")return true;
    if(h!="api.webmaster.yandex.net"||r.method!="GET"||!r.body.empty()||r.credential_header!="OAuth")return false;
    if(p=="/v4/user")return true;
    if(!p.starts_with("/v4/user/"))return false;
    auto rest=std::string_view(p).substr(9);auto sep=rest.find('/');if(sep==std::string_view::npos||!sep||!std::all_of(rest.begin(),rest.begin()+sep,[](char c){return c>='0'&&c<='9';}))return false;
    auto tail=rest.substr(sep);return tail=="/hosts"||endpoint_path(tail,"/hosts/","/summary")||endpoint_path(tail,"/hosts/","/sqi-history");
}
Report query_search_metrics(SearchMetricKind kind,const std::string& raw,std::string_view credential,const std::string& route,const MetricFetch& fetch,std::stop_token stop,std::function<void(const Fact&)> progress){
    Report r;r.title=metric_kind_name(kind);r.route=route;r.started=utc_now();r.state=TaskState::running;
    auto note=[&](std::string stage,std::string state,std::string detail){Fact f{std::move(stage),std::move(state),std::move(detail),0};r.facts.push_back(f);if(progress)progress(f);};
    auto request=[&](MetricRequest q){
        if(stop.stop_requested())throw std::runtime_error("Отменено");
        if(!valid_metric_request(q))throw std::logic_error("Запрос вне разрешённого API");
        auto reply=fetch(q,credential,stop);if(stop.stop_requested())throw std::runtime_error("Отменено");if(reply.status!=200)throw std::runtime_error(status_message(reply.status));
        if(!reply.body.is_object())throw std::runtime_error("Неожиданная структура ответа API");return reply.body;
    };
    unsigned measured=0;
    auto numeric=[&](const Json& x,std::string stage,double min,double max,std::string suffix,int precision=1,double factor=1.0){
        if(auto v=number(x,min,max)){note(std::move(stage),"observed",decimal(*v*factor,precision)+suffix);++measured;}else note(std::move(stage),"unavailable","Нет подтверждённых данных");
    };
    auto count=[&](const Json& x,std::string stage){if(auto v=integer(x)){note(std::move(stage),"observed",std::to_string(*v));++measured;}else note(std::move(stage),"unavailable","Нет подтверждённых данных");};
    try{
        auto target=validate_metric_target(kind,raw);validate_metric_secret(kind,credential);
        r.target=target.starts_with("sc-domain:")?target:redact_url(target);
        if(pagespeed(kind)){
            const auto strategy=kind==SearchMetricKind::pagespeed_mobile?"mobile":"desktop";
            note("Источник","observed","Google PageSpeed Insights / Lighthouse · "+std::string(strategy)+" · URL передан Google по явному запросу");
            auto q=MetricRequest{Url::parse("https://www.googleapis.com/pagespeedonline/v5/runPagespeed?url="+metric_percent_encode(target)+"&strategy="+strategy+"&category=performance&category=accessibility&category=best-practices&category=seo"),"GET","","x-goog-api-key"};
            auto data=request(q);auto& lighthouse=child(data,"lighthouseResult");auto& categories=child(lighthouse,"categories");auto& audits=child(lighthouse,"audits");
            for(auto [key,label]:std::array<std::pair<const char*,const char*>,4>{{{"performance","Lighthouse · производительность"},{"accessibility","Lighthouse · доступность"},{"best-practices","Lighthouse · практики"},{"seo","Lighthouse · SEO"}}})numeric(child(child(categories,key),"score"),label,0,1," / 100",0,100);
            auto& field=child(child(data,"loadingExperience"),"metrics");
            numeric(child(child(field,"LARGEST_CONTENTFUL_PAINT_MS"),"percentile"),"CrUX · LCP",0,600000," мс",0);
            numeric(child(child(field,"INTERACTION_TO_NEXT_PAINT"),"percentile"),"CrUX · INP",0,600000," мс",0);
            numeric(child(child(field,"CUMULATIVE_LAYOUT_SHIFT_SCORE"),"percentile"),"CrUX · CLS",0,100000,"",3,0.01);
            numeric(child(child(field,"FIRST_CONTENTFUL_PAINT_MS"),"percentile"),"CrUX · FCP",0,600000," мс",0);
            numeric(child(child(field,"EXPERIMENTAL_TIME_TO_FIRST_BYTE"),"percentile"),"CrUX · TTFB",0,600000," мс",0);
            numeric(child(child(audits,"largest-contentful-paint"),"numericValue"),"Лаборатория · LCP",0,600000," мс",0);
            numeric(child(child(audits,"cumulative-layout-shift"),"numericValue"),"Лаборатория · CLS",0,1000,"",3);
            numeric(child(child(audits,"total-blocking-time"),"numericValue"),"Лаборатория · TBT",0,600000," мс",0);
            note("Пояснение","observed","CrUX — полевые данные URL; Lighthouse — отдельный лабораторный замер Google. Отсутствие полевых данных не заменяется лабораторными.");
        }else if(kind==SearchMetricKind::search_console){
            auto end=std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())-std::chrono::days(3);auto start=end-std::chrono::days(27);
            auto from=date(start),to=date(end);note("Источник","observed","Google Search Console · итоговые данные Web за "+from+" — "+to);
            auto body=Json{{"startDate",from},{"endDate",to},{"rowLimit",1},{"dataState","final"},{"type","web"}}.dump();
            auto data=request({Url::parse("https://www.googleapis.com/webmasters/v3/sites/"+metric_percent_encode(target)+"/searchAnalytics/query"),"POST",body,"Bearer"});
            const auto& rows=child(data,"rows");if(rows.is_null()||(rows.is_array()&&rows.empty()))note("Google Search Console","unavailable","Нет агрегированных строк за период; это не доказательство нулевого трафика");
            else if(!rows.is_array()||rows.size()!=1||!rows[0].is_object())throw std::runtime_error("Неожиданная структура Search Console");
            else{auto& row=rows[0];numeric(child(row,"clicks"),"Клики",0,1e15,"",0);numeric(child(row,"impressions"),"Показы",0,1e15,"",0);numeric(child(row,"ctr"),"CTR",0,1," %",2,100);numeric(child(row,"position"),"Средняя позиция",0,1e6,"",2);}
        }else{
            static const std::string api="https://api.webmaster.yandex.net/v4/user";
            auto user=request({Url::parse(api),"GET","","OAuth"});auto id=integer(child(user,"user_id"));if(!id||!*id)throw std::runtime_error("Яндекс: не подтверждён идентификатор пользователя");
            auto base=api+"/"+std::to_string(*id)+"/hosts";auto list=request({Url::parse(base),"GET","","OAuth"});const auto& hosts=child(list,"hosts");if(!hosts.is_array()||hosts.size()>10000)throw std::runtime_error("Яндекс: недопустимый список сайтов");
            std::string host_id;unsigned matches=0;auto expected=Url::parse(target).origin();
            for(const auto& item:hosts){auto& url=child(item,"ascii_host_url");auto& verified=child(item,"verified");auto& hid=child(item,"host_id");if(!url.is_string()||!verified.is_boolean()||!verified.get<bool>()||!hid.is_string())continue;
                try{if(Url::parse(url.get<std::string>()).origin()!=expected)continue;auto idstr=hid.get<std::string>();if(idstr.empty()||idstr.size()>512)continue;++matches;host_id=std::move(idstr);}catch(...){}}
            if(matches!=1)throw std::runtime_error("Яндекс: точный подтверждённый HTTP/HTTPS-сайт не найден или неоднозначен");
            note("Источник","observed","Яндекс Вебмастер · выбран точный подтверждённый сайт");
            auto host=base+"/"+metric_percent_encode(host_id);
            auto summary=request({Url::parse(host+"/summary"),"GET","","OAuth"});
            count(child(summary,"sqi"),"ИКС");count(child(summary,"searchable_pages_count"),"Страниц в поиске");count(child(summary,"excluded_pages_count"),"Исключено страниц");
            auto& problems=child(summary,"site_problems");for(const char* category:{"FATAL","CRITICAL","POSSIBLE_PROBLEM","RECOMMENDATION"})count(child(problems,category),"Проблемы · "+std::string(category));
            try{
                auto history=request({Url::parse(host+"/sqi-history"),"GET","","OAuth"});auto& points=child(history,"points");std::string latest;std::optional<std::int64_t> value;
                if(points.is_array()&&points.size()<=10000)for(const auto& point:points){auto& stamp=child(point,"date");auto n=integer(child(point,"value"));if(stamp.is_string()&&n){auto s=stamp.get<std::string>();if(is_date(s)&&s.size()<=40&&s>latest){latest=std::move(s);value=n;}}}
                if(value){note("История ИКС","observed",latest.substr(0,10)+" · "+std::to_string(*value));++measured;}else note("История ИКС","unavailable","Нет измерений");
            }catch(...){if(stop.stop_requested())throw;note("История ИКС","unavailable","Не получена от API; текущая статистика сохранена");}
        }
        r.state=TaskState::completed;r.result=measured?"metrics_observed":"metrics_no_data";
    }catch(const std::exception& e){if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";}else{r.state=TaskState::failed;r.result="metrics_error";note("Метрики","error",e.what());}}
    catch(...){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"Отменено":"metrics_error";if(!stop.stop_requested())note("Метрики","error","Не удалось получить ответ API");}
    r.finished=utc_now();return r;
}
}
