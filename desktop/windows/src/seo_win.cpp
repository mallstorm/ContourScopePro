#include "contour/seo_win.hpp"
#include "contour/sitemap_win.hpp"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <array>
#include <deque>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
struct Internet{HINTERNET h{};explicit Internet(HINTERNET value):h(value){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
struct Cancelled{};struct Budget{};
std::string lowercase(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;}
struct Response{int status{};std::string type,body,redirect,xrobots;bool complete=false;};
std::string header(HINTERNET request,DWORD query,const wchar_t* name=WINHTTP_HEADER_NAME_BY_INDEX){
    std::array<wchar_t,8193> buffer{};DWORD count=static_cast<DWORD>(buffer.size()*sizeof(wchar_t));
    if(!WinHttpQueryHeaders(request,query,name,buffer.data(),&count,WINHTTP_NO_HEADER_INDEX))return {};
    return utf8(std::wstring(buffer.data()));
}
std::string mime(std::string s){auto end=s.find(';');if(end!=std::string::npos)s.resize(end);return lowercase(trim(s));}
struct Fetcher{
    Url origin;std::stop_token stop;std::chrono::steady_clock::time_point deadline=std::chrono::steady_clock::now()+std::chrono::seconds(90);
    Internet session{WinHttpOpen(L"ContourScopePro",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
    Internet connection;
    unsigned requests=0;std::chrono::steady_clock::time_point last_request{};
    explicit Fetcher(Url u,std::stop_token s):origin(std::move(u)),stop(s),connection(session.h?WinHttpConnect(session.h,wide(origin.host).c_str(),origin.port,0):nullptr){
        if(!session.h||!connection.h||!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))throw std::runtime_error("WinHTTP недоступен");
    }
    void check(){if(stop.stop_requested())throw Cancelled{};if(std::chrono::steady_clock::now()>=deadline)throw Budget{};}
    Response once(const Url& target,std::size_t limit){
        check();if(target.origin()!=origin.origin())throw std::invalid_argument("Внешний адрес запрещён");
        if(++requests>400)throw Budget{};
        if(last_request!=std::chrono::steady_clock::time_point{})std::this_thread::sleep_until(last_request+std::chrono::milliseconds(100));check();last_request=std::chrono::steady_clock::now();
        Internet req(WinHttpOpenRequest(connection.h,L"GET",wide(target.path).c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,target.secure()?WINHTTP_FLAG_SECURE:0));
        if(!req.h)throw std::runtime_error("WinHTTP request");
        DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))throw std::runtime_error("WinHTTP policy");
        if(!WinHttpSendRequest(req.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)){auto e=GetLastError();check();throw std::runtime_error("WinHTTP "+std::to_string(e));}
        check();DWORD status=0,n=sizeof(status);if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("HTTP status unavailable");
        Response r;r.status=static_cast<int>(status);r.type=mime(header(req.h,WINHTTP_QUERY_CONTENT_TYPE));r.xrobots=header(req.h,WINHTTP_QUERY_CUSTOM,L"X-Robots-Tag");
        if(status>=300&&status<400){r.redirect=header(req.h,WINHTTP_QUERY_LOCATION);return r;}
        if(status!=200)return r;
        std::array<char,16384> chunk{};for(;;){check();DWORD got=0;if(!WinHttpReadData(req.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got)){auto e=GetLastError();check();throw std::runtime_error("WinHTTP read "+std::to_string(e));}
            if(!got){r.complete=true;break;}if(r.body.size()+got>limit)break;r.body.append(chunk.data(),got);}
        return r;
    }
    std::pair<Url,Response> get(Url target,std::size_t limit,const RobotsPolicy* policy=nullptr){
        for(unsigned i=0;i<=3;++i){
            if(policy&&!policy->allowed(target))return {target,Response{0,"","","","",false}};
            auto r=once(target,limit);if(r.status<300||r.status>=400||r.redirect.empty()||i==3)return {target,std::move(r)};
            auto next=same_origin_link(target,r.redirect);if(!next)return {target,std::move(r)};
            if(next->string()==target.string())return {target,std::move(r)};
            target=std::move(*next);
        }
        throw std::logic_error("redirect budget");
    }
};
bool valid_text(const std::string& s){if(s.find('\0')!=std::string::npos)return false;try{(void)Json(s).dump();return true;}catch(...){return false;}}
std::string path_label(const Url& u){auto p=u.path;if(p.size()>240)p=p.substr(0,240)+"…";return p;}
std::string fingerprint(std::string s){return lowercase(trim(s));}
}
Report crawl_site(const SeoCrawlOptions& options,std::stop_token stop,Progress progress){
    Report r;r.title="SEO · обход сайта";r.target=redact_url(options.root.string());r.route=options.route_context;r.started=utc_now();r.state=TaskState::running;
    auto add=[&](std::string stage,std::string state,std::string detail){Fact f{std::move(stage),std::move(state),std::move(detail),0};r.facts.push_back(f);if(progress)progress(f);};
    try{
        if(stop.stop_requested())throw Cancelled{};
        if(options.max_pages<1||options.max_pages>100||options.max_depth>5||options.root.path.find('?')!=std::string::npos||options.root.path.find('%')!=std::string::npos||!same_origin_link(options.root,options.root.string()))throw std::invalid_argument("Обход: 1–100 страниц, глубина до 5, без query и кодированных URL");
        Fetcher fetch(options.root,stop);r.units_total=options.max_pages;
        auto robots_url=Url::parse(options.root.origin()+"/robots.txt");
        auto [robots_final,robots_response]=fetch.get(robots_url,256*1024);(void)robots_final;
        RobotsPolicy policy;
        if(robots_response.status==404||robots_response.status==410){policy.allow_all=true;add("robots.txt","observed","HTTP "+std::to_string(robots_response.status)+" · ограничений не опубликовано");}
        else if(robots_response.status==200&&robots_response.complete&&robots_response.type=="text/plain"&&valid_text(robots_response.body)){
            if(trim(robots_response.body).starts_with("<")||lowercase(robots_response.body).find("<html")!=std::string::npos)throw std::runtime_error("robots.txt: получен HTML вместо правил, обход отменён");
            policy=parse_robots(robots_response.body);add("robots.txt","observed","Применено правил: "+std::to_string(policy.rules.size()));
        }else throw std::runtime_error("robots.txt недоступен, нестандартен или неполон; обход остановлен безопасно (HTTP "+std::to_string(robots_response.status)+")");
        struct Item{Url url;unsigned depth;};
        std::deque<Item> queue;std::set<std::string> discovered,finals;
        queue.push_back({options.root,0});discovered.insert(options.root.string());
        unsigned blocked=0,broken=0,unknown=0,html=0;bool throttled=false,discovery_limited=false,depth_limited=false;
        // A one-page check does not fetch extra sitemap documents. Otherwise,
        // read at most four explicitly same-origin XML documents under robots policy.
        if(options.max_pages>1&&options.max_depth>0){
            std::deque<std::pair<Url,unsigned>> maps;std::set<std::string> seen_maps;
            auto add_map=[&](std::string_view raw,unsigned depth){auto parsed=same_origin_link(options.root,raw);if(parsed&&policy.allowed(*parsed)&&seen_maps.size()<16&&seen_maps.insert(parsed->string()).second)maps.emplace_back(*parsed,depth);};
            for(const auto& location:policy.sitemap_urls)add_map(location,0);
            if(maps.empty())add_map("/sitemap.xml",0);
            unsigned documents=0,seeds=0;
            while(!maps.empty()&&documents<4){
                auto [where,depth]=maps.front();maps.pop_front();++documents;
                try{
                    auto [final,response]=fetch.get(where,2*1024*1024,&policy);(void)final;
                    if(response.status!=200||!response.complete||(response.type!="application/xml"&&response.type!="text/xml"&&response.type!="application/sitemap+xml")){
                        add("Sitemap","unavailable",path_label(where)+" · HTTP "+std::to_string(response.status)+" или неподдерживаемый XML");continue;
                    }
                    auto doc=parse_sitemap_xml(response.body);add("Sitemap","observed",path_label(where)+" · loc: "+std::to_string(doc.locations.size()));
                    if(doc.index){if(depth<1)for(const auto& item:doc.locations)add_map(item,depth+1);continue;}
                    for(const auto& item:doc.locations){if(discovered.size()>=options.max_pages*4){discovery_limited=true;break;}auto next=same_origin_link(options.root,item);if(next&&policy.allowed(*next)&&discovered.insert(next->string()).second){queue.push_back({*next,1});++seeds;}}
                }catch(const Cancelled&){throw;}catch(const Budget&){throw;}catch(const std::exception& e){add("Sitemap","unavailable",e.what());}
            }
            add("Sitemap","observed","Документов рассмотрено: "+std::to_string(documents)+" · новых URL: "+std::to_string(seeds)+" · только один origin; gzip не разбирается.");
        }std::map<std::string,unsigned> titles,descriptions;
        while(!queue.empty()&&r.units_done<options.max_pages){
            fetch.check();auto item=std::move(queue.front());queue.pop_front();
            if(!policy.allowed(item.url)){++blocked;add("robots.txt","blocked",path_label(item.url));continue;}
            ++r.units_done;
            const auto label="Страница "+std::to_string(r.units_done);
            try{
                auto [final,res]=fetch.get(item.url,2*1024*1024,&policy);
                if(res.status==0){++blocked;add(label,"blocked","Переход запрещён robots.txt");continue;}
                if(!finals.insert(final.string()).second){add(label,"observed",path_label(item.url)+" · уже проверенный конечный адрес");continue;}
                add(label,res.status==200?"observed":res.status>=400&&res.status<500?"warning":"observed",path_label(item.url)+" · HTTP "+std::to_string(res.status));
                if(res.status==429||res.status==503){++unknown;throttled=true;add(label,"warning","Сервер ограничил запросы; обход остановлен");break;}
                if(res.status>=400&&res.status<500){if(res.status==404||res.status==410)++broken;else ++unknown;continue;}
                if(res.status!=200){++unknown;continue;}
                if(!res.complete||!valid_text(res.body)||(res.type!="text/html"&&res.type!="application/xhtml+xml")){add(label,"unavailable","Не HTML UTF-8 или тело неполное; SEO не оценивается");++unknown;continue;}
                auto page=inspect_html(res.body);if(!page.parsed){++unknown;add(label,"unavailable","Нет распознаваемых HTML-тегов");continue;}++html;
                if(!res.xrobots.empty()){if(!page.robots.empty())page.robots+=",";page.robots+=res.xrobots;}
                for(auto fact:seo_facts(page,final))add(label+" · "+fact.stage,fact.state,fact.detail);
                if(!page.title.empty())++titles[fingerprint(page.title)];if(!page.description.empty())++descriptions[fingerprint(page.description)];
                if(item.depth>=options.max_depth){if(!page.links.empty())depth_limited=true;continue;}
                Url base=final;if(!page.base_href.empty()){auto b=same_origin_link(final,page.base_href);if(!b){add(label,"warning","Внешний или нестандартный base href; новые ссылки пропущены");continue;}base=*b;}
                for(const auto& link:page.links){if(discovered.size()>=options.max_pages*4){discovery_limited=true;break;}auto candidate=same_origin_link(base,link);if(candidate&&discovered.insert(candidate->string()).second)queue.push_back({*candidate,item.depth+1});}
            }catch(const Cancelled&){throw;}catch(const Budget&){throw;}catch(const std::exception& e){++unknown;add(label,"unavailable",e.what());}
        }
        auto duplicate=[](const auto& map){unsigned n=0;for(const auto& [key,count]:map)if(count>1)n+=count;return n;};
        const auto dt=duplicate(titles),dd=duplicate(descriptions);
        add("Итог · ссылки",broken?"warning":"observed","404/410: "+std::to_string(broken)+" · без подтверждения: "+std::to_string(unknown)+" · запрещено robots: "+std::to_string(blocked));
        add("Итог · SEO",dt||dd?"warning":"observed","HTML: "+std::to_string(html)+" · дубли Title: "+std::to_string(dt)+" · дубли Description: "+std::to_string(dd));
        add("Ограничения","observed","Один origin, без cookies/авторизации, JavaScript, сторонних ссылок, URL с query и кодированных путей. Обход не доказывает индексацию.");
        r.state=TaskState::completed;r.result=queue.empty()&&!throttled&&!discovery_limited&&!depth_limited?"seo_crawl":"seo_crawl_limited";
        if(discovery_limited||depth_limited)add("Лимит","observed","Ограничен список найденных ссылок или глубина обхода");
    }catch(const Cancelled&){r.state=TaskState::cancelled;r.result="Отменено";}
    catch(const Budget&){r.state=TaskState::completed;r.result="seo_crawl_limited";add("Лимит","observed","Достигнут предел времени или количества запросов");}
    catch(const std::exception& e){r.state=TaskState::failed;r.result="seo_crawl_failed";add("Ошибка","error",e.what());}
    r.finished=utc_now();return r;
}
}
