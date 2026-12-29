#include "contour/ip_lookup_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <stdexcept>
namespace contour {
namespace {
struct Internet{HINTERNET h;explicit Internet(HINTERNET v):h(v){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
struct Cancelled{};
[[noreturn]] void net_fail(const char* what){auto code=GetLastError();throw std::runtime_error(std::string(what)+" (Windows "+std::to_string(code)+")");}
void check(std::stop_token stop,const std::chrono::steady_clock::time_point& deadline){if(stop.stop_requested())throw Cancelled{};if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("Истекло время запроса");}
std::string header(HINTERNET req,DWORD query){
    std::array<wchar_t,2049> buffer{};DWORD n=static_cast<DWORD>(buffer.size()*sizeof(wchar_t));
    if(!WinHttpQueryHeaders(req,query,WINHTTP_HEADER_NAME_BY_INDEX,buffer.data(),&n,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Отсутствует допустимый HTTP-заголовок");
    return utf8(std::wstring(buffer.data()));
}
std::string lookup_local_socket(HINTERNET request){
    WINHTTP_CONNECTION_INFO info{};info.cbSize=sizeof(info);DWORD bytes=sizeof(info);
    if(!WinHttpQueryOption(request,WINHTTP_OPTION_CONNECTION_INFO,&info,&bytes)||bytes<sizeof(info))return {};
    char value[INET6_ADDRSTRLEN]{};auto* a=reinterpret_cast<const SOCKADDR*>(&info.LocalAddress);
    if(a->sa_family==AF_INET&&InetNtopA(AF_INET,const_cast<IN_ADDR*>(&reinterpret_cast<const sockaddr_in*>(a)->sin_addr),value,sizeof(value)))return value;
    if(a->sa_family==AF_INET6&&InetNtopA(AF_INET6,const_cast<IN6_ADDR*>(&reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr),value,sizeof(value)))return value;
    return {};
}
Json document_json(const std::string& body){
    std::size_t nodes=0;return Json::parse(body,[&](int depth,Json::parse_event_t event,const Json& value){
        if(depth>48||++nodes>100000)throw std::runtime_error("Лимит структуры JSON");
        if((event==Json::parse_event_t::key||event==Json::parse_event_t::value)&&value.is_string()&&value.get_ref<const std::string&>().size()>32768)throw std::runtime_error("Лимит строки JSON");return true;
    });
}
void append(Report& r,const Progress& cb,Fact fact){r.facts.push_back(fact);if(cb)cb(fact);}
Report initial(std::string title,std::string target,const std::string& route){
    Report r;r.title=std::move(title);r.target=std::move(target);r.route=route;r.started=utc_now();r.state=TaskState::running;return r;
}
void failed(Report& r,const Progress& cb,const std::exception& e,std::stop_token stop){
    if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";return;}
    append(r,cb,{"Lookup","error",e.what(),0});r.state=TaskState::failed;r.result="lookup_error";
}
}
LookupDocument lookup_document(const Url& endpoint,std::size_t max_bytes,std::stop_token stop){
    if(!endpoint.secure()||max_bytes<128||max_bytes>512*1024||endpoint.path.size()>2048)throw std::invalid_argument("Недопустимый HTTPS-запрос");
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);check(stop,deadline);
    Internet session(WinHttpOpen(L"ContourScopePro/Windows registry",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));if(!session.h)net_fail("WinHTTP");
    if(!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))net_fail("HTTPS: тайм-аут");
    const auto host=wide(endpoint.host),path=wide(endpoint.path);
    Internet connection(WinHttpConnect(session.h,host.c_str(),endpoint.port,0));if(!connection.h)net_fail("HTTPS: подключение");
    const wchar_t* accept[]={L"application/rdap+json",L"application/json",nullptr};
    Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE));if(!request.h)net_fail("HTTPS: запрос");
    DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
    if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))net_fail("HTTPS: параметры");
    check(stop,deadline);if(!WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)){check(stop,deadline);net_fail("HTTPS: отправка");}
    check(stop,deadline);if(!WinHttpReceiveResponse(request.h,nullptr)){check(stop,deadline);net_fail("HTTPS: ответ");}
    check(stop,deadline);const auto local_source=lookup_local_socket(request.h);DWORD status=0,n=sizeof(status);
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))net_fail("HTTPS: код HTTP");
    if(status>=300&&status<400)return {static_cast<int>(status),{},header(request.h,WINHTTP_QUERY_LOCATION),local_source};
    if(status!=200)return {static_cast<int>(status),{},{},local_source};
    auto mime=trim(header(request.h,WINHTTP_QUERY_CONTENT_TYPE));std::transform(mime.begin(),mime.end(),mime.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});auto sep=mime.find(';');if(sep!=std::string::npos)mime=trim(mime.substr(0,sep));
    if(mime!="application/json"&&mime!="application/rdap+json")throw std::runtime_error("Ответ не является JSON/RDAP");
    std::array<char,4096> buffer{};std::string body;
    while(true){check(stop,deadline);DWORD got=0;if(!WinHttpReadData(request.h,buffer.data(),static_cast<DWORD>(buffer.size()),&got)){check(stop,deadline);net_fail("HTTPS: чтение");}
        if(!got)break;if(body.size()+got>max_bytes)throw std::runtime_error("Превышен лимит ответа реестра");body.append(buffer.data(),got);}
    check(stop,deadline);return {200,document_json(body),{},local_source};
}
Report diagnose_ip_lookup(const LookupTarget& target,bool bgp,const std::string& route,std::stop_token stop,Progress progress){
    auto r=initial("Поиск IP / ASN",target.canonical,route);
    try{
        if(stop.stop_requested())throw Cancelled{};
        if(!target.public_scope){append(r,progress,{"Lookup target","observed","Локальный или специальный диапазон. Публичные запросы не отправляются.",0});r.state=TaskState::completed;r.result="local_address";r.finished=utc_now();return r;}
        auto started=std::chrono::steady_clock::now();
        auto bootstrap=lookup_document(Url::parse(rdap_bootstrap_url(target.kind)),128*1024,stop);
        if(bootstrap.status!=200)throw std::runtime_error("IANA HTTP "+std::to_string(bootstrap.status));
        auto endpoint=rdap_query_url(bootstrap.body,target);
        append(r,progress,{"RDAP source","observed","IANA → "+endpoint.origin(),std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()});
        LookupDocument data;
        for(int round=0;round<=2;++round){
            data=lookup_document(endpoint,512*1024,stop);if(data.status==200)break;
            if(data.status<300||data.status>=400||round==2)throw std::runtime_error("RDAP HTTP "+std::to_string(data.status));
            endpoint=rdap_redirect_url(endpoint,data.location,target);append(r,progress,{"RDAP source","observed","Официальное перенаправление → "+endpoint.origin(),0});
        }
        for(auto fact:rdap_registration(data.body,target))append(r,progress,std::move(fact));
        if(bgp&&target.kind!=LookupKind::asn&&!stop.stop_requested()){
            try{
                // public validated literal contains only ASCII decimal/hex/colon/dot.
                auto result=lookup_document(Url::parse("https://stat.ripe.net/data/network-info/data.json?resource="+target.canonical),128*1024,stop);
                if(result.status!=200)throw std::runtime_error("RIPEstat HTTP "+std::to_string(result.status));
                for(auto fact:ripe_network_info(result.body,target))append(r,progress,std::move(fact));
            }catch(const Cancelled&){throw;}
            catch(const std::exception& e){append(r,progress,{"BGP","error",e.what(),0});}
        }
        if(stop.stop_requested())throw Cancelled{};
        r.state=TaskState::completed;r.result="lookup_success";
    }catch(const Cancelled&){r.state=TaskState::cancelled;r.result="Отменено";}
     catch(const std::exception& e){failed(r,progress,e,stop);}
    r.finished=utc_now();return r;
}
Report diagnose_external_ip(LookupKind family,const std::string& route,std::stop_token stop,Progress progress){
    auto r=initial("Внешний IP",family==LookupKind::ipv4?"local://public-ipv4":"local://public-ipv6",route);
    try{
        if(family==LookupKind::asn)throw std::invalid_argument("Выберите IPv4 или IPv6");
        auto endpoint=Url::parse(family==LookupKind::ipv4?"https://api.ipify.org/?format=json":"https://api6.ipify.org/?format=json");
        auto started=std::chrono::steady_clock::now();auto data=lookup_document(endpoint,1024,stop);
        if(data.status!=200)throw std::runtime_error("Сервис IP HTTP "+std::to_string(data.status));
        auto ip=parse_public_ip_response(data.body,family);
        append(r,progress,{"External IP","observed",ip,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()});
        append(r,progress,{"Lookup source","observed","ipify · видимый адрес текущего маршрута запроса, не обход системного туннеля",0});
        append(r,progress,{"Источник сокета Windows",data.local_source.empty()?"unavailable":"observed",data.local_source.empty()?"Не определён API WinHTTP":data.local_source,0});
        append(r,progress,{"Маршрут сокета","observed","Локальный адрес сокета не доказывает отдельный физический выход или обход VPN",0});
        r.state=TaskState::completed;r.result="lookup_success";
    }catch(const Cancelled&){r.state=TaskState::cancelled;r.result="Отменено";}
     catch(const std::exception& e){failed(r,progress,e,stop);}
    r.finished=utc_now();return r;
}
}
