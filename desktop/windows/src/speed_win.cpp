#include "contour/speed_win.hpp"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
struct Internet{HINTERNET h{};explicit Internet(HINTERNET p):h(p){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
std::string mime(HINTERNET request){
    std::array<wchar_t,512> buf{};DWORD bytes=static_cast<DWORD>(buf.size()*sizeof(wchar_t));
    if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,buf.data(),&bytes,WINHTTP_NO_HEADER_INDEX))return {};
    auto s=utf8(std::wstring(buf.data()));auto end=s.find(';');if(end!=std::string::npos)s.resize(end);s=trim(s);std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;
}
struct Response{std::uint64_t bytes{};std::optional<double> latency;std::string error;};
enum class Operation{ping,download,upload};
class SpeedHttp{
    Internet session{WinHttpOpen(L"ContourScopePro/Windows speed",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
public:
    SpeedHttp(){if(!session.h||!WinHttpSetTimeouts(session.h,2500,2500,4000,4000))throw std::runtime_error("WinHTTP недоступен");}
    Response call(const std::string& raw,Operation kind,std::size_t cap,bool range,bool fixture,std::stop_token stop,Clock::time_point deadline){
        Response result;auto fail=[&](std::string s){result.error=std::move(s);return result;};
        if(stop.stop_requested()||Clock::now()>=deadline)return fail("Остановлено");
        Url url=Url::parse(raw);if(!url.secure()&&!(fixture&&url.host=="127.0.0.1"))return fail("Требуется HTTPS");
        auto started=Clock::now();Internet connection(WinHttpConnect(session.h,wide(url.host).c_str(),url.port,0));if(!connection.h)return fail("WinHTTP connect");
        auto path=wide(url.path);Internet req(WinHttpOpenRequest(connection.h,kind==Operation::upload?L"POST":L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,url.secure()?WINHTTP_FLAG_SECURE:0));if(!req.h)return fail("WinHTTP request");
        DWORD disabled=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)))return fail("WinHTTP policy");
        std::wstring headers=L"Cache-Control: no-cache\r\nPragma: no-cache\r\nAccept-Encoding: identity\r\n";
        if(range&&kind!=Operation::upload)headers+=L"Range: bytes=0-"+std::to_wstring(kind==Operation::ping?0:cap-1)+L"\r\n";
        std::vector<unsigned char> payload;if(kind==Operation::upload){if(!cap||cap>8*1024*1024)return fail("Недопустимый размер передачи");payload.resize(cap);if(BCryptGenRandom(nullptr,payload.data(),static_cast<ULONG>(payload.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return fail("Не удалось создать случайную тестовую нагрузку");headers+=L"Content-Type: application/octet-stream\r\n";}
        if(!WinHttpSendRequest(req.h,headers.c_str(),static_cast<DWORD>(headers.size()),payload.empty()?WINHTTP_NO_REQUEST_DATA:payload.data(),static_cast<DWORD>(payload.size()),static_cast<DWORD>(payload.size()),0)||!WinHttpReceiveResponse(req.h,nullptr))return fail("HTTP/TLS Windows "+std::to_string(GetLastError()));
        if(stop.stop_requested())return fail("Отменено");
        DWORD code=0,n=sizeof(code);if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&code,&n,WINHTTP_NO_HEADER_INDEX))return fail("HTTP-код недоступен");
        if(code<200||code>=300)return fail("HTTP "+std::to_string(code));
        auto header_ms=std::chrono::duration<double,std::milli>(Clock::now()-started).count();auto type=mime(req.h);
        if(kind==Operation::upload){
            // Only an HTTP 2xx confirms receipt by the intended endpoint; a failed
            // send may consume traffic but is never counted as accepted payload.
            if(type=="text/html"){std::array<char,1> first{};DWORD got=0;if(!WinHttpReadData(req.h,first.data(),1,&got)||got)return fail("HTML вместо подтверждения передачи");}
            result.bytes=payload.size();return result;
        }
        if(kind==Operation::ping){
            if(code==204&&!range){result.latency=header_ms;return result;}
            std::array<char,1> first{};DWORD got=0;if(!WinHttpReadData(req.h,first.data(),1,&got))return fail("Тело ping не подтверждено");
            if(type=="text/html"&&got)return fail("HTML вместо тестового отклика");
            if(range&&!got)return fail("Пустой ответ файла");result.latency=header_ms;return result;
        }
        if(type!="application/octet-stream"&&type!="application/x-binary"&&type!="application/force-download"&&type!="binary/octet-stream")return fail("Не бинарный тестовый поток");
        std::array<unsigned char,65536> buffer{};
        while(result.bytes<cap&&!stop.stop_requested()&&Clock::now()<deadline){
            DWORD got=0;auto want=static_cast<DWORD>(std::min<std::uint64_t>(cap-result.bytes,buffer.size()));
            if(!WinHttpReadData(req.h,buffer.data(),want,&got))return fail("Чтение Windows "+std::to_string(GetLastError()));
            if(!got)break;result.bytes+=got;
        }
        if(!result.bytes)return fail("Не получен тестовый payload");return result;
    }
};
bool is_file(const SpeedServer& s){return s.format==SpeedFormat::fixed_file||s.format==SpeedFormat::custom;}
struct Throughput{std::uint64_t bytes{};double elapsed{},peak{};unsigned errors{},requests{};std::string error;LatencyStats loaded;};
Throughput transfer(const SpeedServer& server,const SpeedSettings& settings,bool up,bool fixture,std::stop_token stop,const Progress& progress){
    Throughput result;auto started=Clock::now(),deadline=started+std::chrono::seconds(settings.seconds);
    std::atomic<std::uint64_t> budget{static_cast<std::uint64_t>(settings.cap_mib)*1024*1024},bytes{0};std::atomic<unsigned> request_count{0},errors{0},active{settings.threads};
    std::atomic_bool finished{false};std::mutex mutex;std::string first_error;std::vector<std::optional<double>> loaded;
    auto remember=[&](const std::string& error){++errors;std::lock_guard guard(mutex);if(first_error.empty())first_error=error;};
    auto work=[&](std::stop_token child){
        try{SpeedHttp http;
            while(!child.stop_requested()&&!stop.stop_requested()&&Clock::now()<deadline){
                auto amount=reserve_speed_bytes(budget,1024*1024);if(!amount)break;++request_count;
                auto url=up?server.up:speed_download_url(server,static_cast<std::size_t>(amount));
                auto response=http.call(url,up?Operation::upload:Operation::download,static_cast<std::size_t>(amount),!up&&is_file(server),fixture,stop,deadline);
                if(response.bytes)bytes+=response.bytes;if(!response.error.empty()&&!stop.stop_requested()&&Clock::now()<deadline){remember(response.error);break;}
            }
        }catch(const std::exception& e){remember(e.what());}--active;
    };
    std::vector<std::jthread> threads;threads.reserve(settings.threads);for(unsigned i=0;i<settings.threads;++i)threads.emplace_back(work);
    std::jthread ping_thread;
    if(settings.loaded_ping)ping_thread=std::jthread([&](std::stop_token child){
        try{SpeedHttp http;while(!child.stop_requested()&&!stop.stop_requested()&&!finished&&Clock::now()<deadline&&loaded.size()<30){
            auto p=http.call(server.ping,Operation::ping,1,is_file(server),fixture,stop,deadline);loaded.push_back(p.latency);
            for(int i=0;i<10&&!child.stop_requested()&&!stop.stop_requested()&&!finished;++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }}catch(...){}
    });
    auto last=started;std::uint64_t last_bytes=0;
    while(active){std::this_thread::sleep_for(std::chrono::milliseconds(100));auto now=Clock::now();
        if(now-last>=std::chrono::seconds(1)){auto b=bytes.load();auto instantaneous=speed_mbps(b-last_bytes,std::chrono::duration<double>(now-last).count());result.peak=std::max(result.peak,instantaneous);last=now;last_bytes=b;
            if(progress)progress({up?"Отдача · текущее":"Скачивание · текущее","observed",speed_value(instantaneous,settings.unit)+" · "+std::to_string(b/1024)+" КиБ payload",0});}
    }
    auto ended=Clock::now();finished=true;if(ping_thread.joinable()){ping_thread.request_stop();ping_thread.join();}for(auto& t:threads)t.join();
    result.bytes=bytes.load();result.elapsed=std::chrono::duration<double>(ended-started).count();result.peak=std::max(result.peak,speed_mbps(result.bytes-last_bytes,std::chrono::duration<double>(ended-last).count()));
    result.errors=errors;result.requests=std::min(512u,request_count.load());result.error=first_error;result.loaded=latency_stats(loaded);return result;
}
Report run(const SpeedSettings& settings,std::optional<SpeedServer> selected,const std::string& route,bool fixture,std::stop_token stop,Progress progress){
    Report r;r.title="Скорость сети";r.target="speed://current-route";r.route=route;r.started=utc_now();r.state=TaskState::running;
    auto note=[&](std::string stage,std::string state,std::string detail){Fact f{std::move(stage),std::move(state),std::move(detail),0};r.facts.push_back(f);if(progress)progress(f);};
    auto live=[&](const Fact& f){if(progress)progress(f);};
    auto latency=[&](const LatencyStats& s,const std::string& kind){
        if(s.median_ms)note(kind,"observed",std::to_string(static_cast<int>(*s.median_ms+0.5))+" мс · HTTP до заголовков; "+std::to_string(s.count)+"/"+std::to_string(s.attempts));
        else note(kind,"unavailable","Нет успешных HTTP-проб");
        if(s.jitter_ms)note(kind+" · джиттер","observed",std::to_string(static_cast<int>(*s.jitter_ms+0.5))+" мс");
        if(s.attempts)note(kind+" · неответы","observed",std::to_string(static_cast<int>(s.missing_percent+0.5))+" % HTTP-проб (не потери IP-пакетов)");
    };
    try{
        validate_speed_settings(settings);if(stop.stop_requested())throw std::runtime_error("Отменено");
        if(!selected){
            const auto& list=speed_servers();std::vector<std::optional<double>> results(list.size());std::atomic_size_t next{0};
            auto probe=[&](std::stop_token child){try{SpeedHttp http;while(!child.stop_requested()&&!stop.stop_requested()){auto i=next.fetch_add(1);if(i>=list.size())break;if(settings.do_up&&!settings.do_down&&!settings.do_ping&&list[i].up.empty())continue;
                auto g=http.call(list[i].ping,Operation::ping,1,is_file(list[i]),false,stop,Clock::now()+std::chrono::seconds(5));results[i]=g.latency;}}catch(...){}};
            std::vector<std::jthread> threads;for(int n=0;n<4;++n)threads.emplace_back(probe);for(auto& t:threads)t.join();
            std::optional<std::size_t> best;
            for(std::size_t i=0;i<list.size();++i){
                if(!results[i]){note("Сервер", "unavailable",list[i].name+" · "+list[i].place+" · нет HTTP-ответа");continue;}
                note("Сервер","observed",list[i].name+" · "+list[i].place+" · "+std::to_string(static_cast<unsigned>(*results[i]+0.5))+" мс");
                if(!best||(settings.do_up&&!list[i].up.empty()&&list[*best].up.empty())||((!settings.do_up||list[i].up.empty()==list[*best].up.empty())&&*results[i]<*results[*best]))best=i;
            }
            if(!best)throw std::runtime_error("Нет подтверждённого тестового сервера");selected=list[*best];
        }
        if(stop.stop_requested())throw std::runtime_error("Отменено");const auto& server=*selected;
        note("Выбран","observed",server.name+" · "+server.place+" · "+Url::parse(server.ping).origin());
        note("Лимит","observed",std::to_string(settings.cap_mib)+" МиБ payload на фазу; фактический трафик выше из-за протокольных расходов и неуспешных попыток");
        r.units_total=static_cast<unsigned>(settings.do_ping)+static_cast<unsigned>(settings.do_down)+static_cast<unsigned>(settings.do_up);
        unsigned measured=0,failed=0;
        if(settings.do_ping&&!stop.stop_requested()){
            SpeedHttp http;std::vector<std::optional<double>> probes;unsigned consecutive=0;
            for(unsigned j=0;j<settings.pings&&!stop.stop_requested()&&consecutive<3;++j){auto p=http.call(server.ping,Operation::ping,1,is_file(server),fixture,stop,Clock::now()+std::chrono::seconds(5));probes.push_back(p.latency);consecutive=p.latency?0:consecutive+1;}
            auto s=latency_stats(probes);latency(s,"Задержка");if(s.median_ms)++measured;else ++failed;++r.units_done;
        }
        auto phase=[&](bool up){auto title=up?"Отдача":"Скачивание";
            if(up&&server.up.empty()){note(title,"unavailable","У сервера нет endpoint отдачи");++failed;++r.units_done;return;}
            auto s=transfer(server,settings,up,fixture,stop,live);
            if(s.bytes){++measured;note(title,"observed",speed_value(speed_mbps(s.bytes,s.elapsed),settings.unit)+" · payload "+std::to_string(s.bytes)+" Б · запросов "+std::to_string(s.requests));note(std::string(title)+" · пик","observed",speed_value(s.peak,settings.unit)+" по интервалам завершённых порций");}
            else{++failed;note(title,"unavailable",s.error.empty()?"Подтверждённых данных нет":s.error);}
            if(s.errors&&s.bytes){++failed;note(std::string(title)+" · неполный тест","warning",std::to_string(s.errors)+" ошибок · "+s.error);}
            if(settings.loaded_ping)latency(s.loaded,std::string(title)+" · HTTP под нагрузкой");
            ++r.units_done;
        };
        if(settings.do_down&&!stop.stop_requested())phase(false);if(settings.do_up&&!stop.stop_requested())phase(true);
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";}
        else if(!measured){r.state=TaskState::failed;r.result="speed_no_data";}
        else{r.state=TaskState::completed;r.result=failed?"speed_partial":"speed_observed";}
    }catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"Отменено":"speed_no_data";if(!stop.stop_requested())note("Скорость","error",e.what());}
    r.finished=utc_now();return r;
}
}
Report run_speed_test(const SpeedSettings& s,const std::string& id,const std::string& down,const std::string& up,const std::string& route,std::stop_token stop,Progress progress){
    std::optional<SpeedServer> selected;
    if(!s.automatic){if(id=="custom")selected=custom_speed_server(down,up);else{for(const auto& server:speed_servers())if(server.id==id)selected=server;if(!selected)throw std::invalid_argument("Сервер не найден");}}
    return run(s,selected,route,false,stop,std::move(progress));
}
Report run_speed_fixture(const SpeedSettings& settings,const Url& origin,std::stop_token stop,Progress progress){
    if(origin.host!="127.0.0.1"||origin.secure()||origin.path!="/")throw std::invalid_argument("Только собственная loopback HTTP фикстура");
    SpeedServer s{"fixture","Локальный стенд","127.0.0.1",origin.origin()+"/ping",origin.origin()+"/down",origin.origin()+"/up",SpeedFormat::bytes_query};s.down+="?bytes=%d";
    return run(settings,s,"owned loopback",true,stop,std::move(progress));
}
}
