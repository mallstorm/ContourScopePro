#include "contour/subscription_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace {
struct Internet { HINTERNET h{};explicit Internet(HINTERNET x):h(x){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete; };
struct ClearText {std::string value;~ClearText(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}};
[[noreturn]] void fail(const char* stage){auto code=GetLastError();throw std::runtime_error(std::string(stage)+" (Windows "+std::to_string(code)+")");}
}
static SubscriptionPlan download_list(const std::string& url,std::stop_token stop,const std::string* source_protocol){
    Url target;try{target=Url::parse(url);if(!target.secure()||url.find('#')!=std::string::npos)throw std::invalid_argument("https");}catch(...){throw std::invalid_argument("Нужна корректная ссылка HTTPS на подписку без фрагмента или логина в адресе");}
    const auto begin=std::chrono::steady_clock::now();
    auto check=[&]{if(stop.stop_requested())throw std::runtime_error("Загрузка отменена");if(std::chrono::steady_clock::now()-begin>std::chrono::seconds(30))throw std::runtime_error("Истекло время загрузки подписки");};
    check();
    Internet session(WinHttpOpen(L"ContourScopePro/Windows",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session.h)fail("Не удалось открыть HTTPS");
    if(!WinHttpSetTimeouts(session.h,4000,4000,4000,5000))fail("Тайм-аут HTTPS");
    const auto host=wide(target.host);
    Internet connection(WinHttpConnect(session.h,host.c_str(),target.port,0));if(!connection.h)fail("Подключение HTTPS");
    // Redirects are never automatic: a secret in the subscription path/query must not be sent to another origin.
    for(int redirects=0;redirects<=3;++redirects){
        check();const auto path=wide(target.path);
        const wchar_t* accept[]={L"text/plain",L"application/octet-stream",L"*/*",nullptr};
        Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE));
        if(!request.h)fail("Запрос HTTPS");
        DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))fail("Настройки HTTPS");
        if(!WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0))fail("Отправка HTTPS");
        check();if(!WinHttpReceiveResponse(request.h,nullptr))fail("Ответ HTTPS");
        check();DWORD status=0,bytes=sizeof(status);
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&bytes,WINHTTP_NO_HEADER_INDEX))fail("Код HTTP");
        if(status>=300&&status<400){
            if(redirects==3)throw std::runtime_error("Слишком много перенаправлений подписки");
            std::array<wchar_t,4097> loc{};DWORD n=static_cast<DWORD>(loc.size()*sizeof(wchar_t));
            if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,loc.data(),&n,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Ссылка подписки перенаправлена без допустимого Location");
            std::string location;Url next;
            try{location=utf8(std::wstring(loc.data()));if(location.starts_with("/")&&!location.starts_with("//"))location=target.origin()+location;next=Url::parse(location);}catch(...){throw std::runtime_error("Неподдерживаемое перенаправление подписки");}
            if(next.origin()!=target.origin()||location.find('#')!=std::string::npos)throw std::runtime_error("Перенаправление на другой адрес отклонено. Введите конечную ссылку.");
            target=std::move(next);continue;
        }
        if(status!=200)throw std::runtime_error("Сервер подписки ответил HTTP "+std::to_string(status));
        ClearText body;std::array<char,16384> chunk{};
        while(true){
            check();DWORD got=0;if(!WinHttpReadData(request.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got))fail("Чтение подписки");
            if(!got)break;if(body.value.size()+got>1024*1024)throw std::runtime_error("Подписка превышает 1 МБ");
            body.value.append(chunk.data(),got);SecureZeroMemory(chunk.data(),got);
        }
        check();return source_protocol?parse_source_list(std::move(body.value),*source_protocol):parse_subscription(std::move(body.value));
    }
    throw std::runtime_error("Перенаправление подписки не завершилось");
}
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop){return download_list(url,stop,nullptr);}
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop){return download_list(url,stop,&protocol);}
}
