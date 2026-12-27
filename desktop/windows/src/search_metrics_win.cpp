#include "contour/search_metrics_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>
namespace contour {
namespace {
struct Internet{HINTERNET h{};explicit Internet(HINTERNET value):h(value){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
struct SecretHeader{std::wstring text;~SecretHeader(){if(!text.empty())SecureZeroMemory(text.data(),text.size()*sizeof(wchar_t));}};
[[noreturn]] void net(const char* what){auto code=GetLastError();throw std::runtime_error(std::string(what)+" (Windows "+std::to_string(code)+")");}
void check(std::stop_token stop,std::chrono::steady_clock::time_point deadline){if(stop.stop_requested())throw std::runtime_error("Отменено");if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("Истекло время запроса API");}
Json parse_document(const std::string& body){
    std::size_t nodes=0;
    try{return Json::parse(body,[&](int depth,Json::parse_event_t event,const Json& value){
        if(depth>60||++nodes>1000000)throw std::runtime_error("Превышен лимит структуры JSON");
        if((event==Json::parse_event_t::key||event==Json::parse_event_t::value)&&value.is_string()&&value.get_ref<const std::string&>().size()>2*1024*1024)throw std::runtime_error("Превышен лимит строки JSON");return true;
    });}catch(...){throw std::runtime_error("Некорректный или слишком сложный ответ JSON API");}
}
MetricResponse send(const MetricRequest& q,std::string_view credential,const Url& endpoint,std::stop_token stop){
    if(!valid_metric_request(q))throw std::invalid_argument("Запрос вне разрешённых API");
    const bool psi=q.credential_header=="x-goog-api-key";
    validate_metric_secret(psi?SearchMetricKind::pagespeed_mobile:q.credential_header=="Bearer"?SearchMetricKind::search_console:SearchMetricKind::yandex,credential);
    if(!endpoint.secure()||endpoint.path!=q.endpoint.path)throw std::invalid_argument("Недопустимый HTTPS endpoint");
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(psi?90:20);
    check(stop,deadline);
    Internet session(WinHttpOpen(L"ContourScopePro/Windows metrics",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));if(!session.h)net("WinHTTP API");
    if(!WinHttpSetTimeouts(session.h,4000,4000,5000,psi?60000:10000))net("Настройки тайм-аутов API");
    Internet connection(WinHttpConnect(session.h,wide(endpoint.host).c_str(),endpoint.port,0));if(!connection.h)net("Подключение API");
    const auto method=wide(q.method),path=wide(endpoint.path);
    const wchar_t* accept[]={L"application/json",nullptr};
    Internet request(WinHttpOpenRequest(connection.h,method.c_str(),path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_ESCAPE_DISABLE));if(!request.h)net("Запрос API");
    DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
    if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))net("Защита запроса API");
    SecretHeader headers;headers.text=L"Accept: application/json\r\n";
    if(q.method=="POST")headers.text+=L"Content-Type: application/json\r\n";
    if(!credential.empty()){
        headers.text+=psi?L"x-goog-api-key: ":q.credential_header=="Bearer"?L"Authorization: Bearer ":L"Authorization: OAuth ";
        for(char c:credential)headers.text+=static_cast<wchar_t>(c);headers.text+=L"\r\n";
    }
    auto body_len=static_cast<DWORD>(q.body.size());
    if(!WinHttpSendRequest(request.h,headers.text.c_str(),static_cast<DWORD>(headers.text.size()),body_len?const_cast<char*>(q.body.data()):WINHTTP_NO_REQUEST_DATA,body_len,body_len,0)){check(stop,deadline);net("Отправка API");}
    check(stop,deadline);if(!WinHttpReceiveResponse(request.h,nullptr)){check(stop,deadline);net("Ответ API");}
    check(stop,deadline);DWORD status=0,n=sizeof(status);if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))net("Код HTTP API");
    if(status!=200)return {static_cast<int>(status),{}};
    std::array<wchar_t,1024> mime_raw{};n=static_cast<DWORD>(mime_raw.size()*sizeof(wchar_t));
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,mime_raw.data(),&n,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Отсутствует Content-Type API");
    auto mime=utf8(std::wstring(mime_raw.data()));auto semi=mime.find(';');if(semi!=std::string::npos)mime.resize(semi);mime=trim(mime);std::transform(mime.begin(),mime.end(),mime.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});if(mime!="application/json")throw std::runtime_error("Ответ API не является JSON");
    const std::size_t limit=psi?8*1024*1024:1024*1024;
    std::string raw;std::array<char,16384> buffer{};while(true){
        check(stop,deadline);DWORD got=0;if(!WinHttpReadData(request.h,buffer.data(),static_cast<DWORD>(buffer.size()),&got)){check(stop,deadline);net("Чтение API");}
        if(!got)break;if(raw.size()+got>limit)throw std::runtime_error("Превышен лимит ответа API");raw.append(buffer.data(),got);
    }
    check(stop,deadline);return {200,parse_document(raw)};
}
}
MetricResponse native_metrics_request(const MetricRequest& request,std::string_view credential,std::stop_token stop){return send(request,credential,request.endpoint,stop);}
MetricResponse fixture_metrics_request(const MetricRequest& request,std::string_view credential,const Url& loopback,std::stop_token stop){
    if(loopback.host!="127.0.0.1"||!loopback.secure()||loopback.path!="/"||(credential!="FixtureToken"&&credential!="FixtureKey"&&!credential.empty()))throw std::invalid_argument("Нужна локальная TLS фикстура и синтетический ключ");
    auto endpoint=loopback;endpoint.path=request.endpoint.path;return send(request,credential,endpoint,stop);
}
}
