#include "contour/dish_download_win.hpp"
#include <windows.h>
#include <winhttp.h>
#include <array>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace{
struct Http{HINTERNET value=nullptr;explicit Http(HINTERNET v):value(v){}~Http(){if(value)WinHttpCloseHandle(value);}};
void check(bool ok,const char* stage){if(!ok)throw std::runtime_error(std::string("DVB HTTPS: ")+stage+" · WinHTTP "+std::to_string(GetLastError()));}
DishCatalog load(const wchar_t* host,unsigned short port,const wchar_t* path,std::stop_token stop,std::string* raw=nullptr){
    using Clock=std::chrono::steady_clock;auto deadline=Clock::now()+std::chrono::seconds(40);
    auto active=[&]{if(stop.stop_requested())throw std::runtime_error("DVB: отменено");if(Clock::now()>=deadline)throw std::runtime_error("DVB: истёк общий тайм-аут");};active();
    Http session(WinHttpOpen(L"ContourScopePro DVB/1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));check(session.value!=nullptr,"создание сеанса");
    check(WinHttpSetTimeouts(session.value,7000,7000,5000,5000)!=FALSE,"тайм-ауты");
    Http connection(WinHttpConnect(session.value,host,port,0));check(connection.value!=nullptr,"подключение");
    Http request(WinHttpOpenRequest(connection.value,L"GET",path,nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));check(request.value!=nullptr,"создание запроса");
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    check(WinHttpSetOption(request.value,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable))!=FALSE,"отключение редиректов/авторизации");
    active();check(WinHttpSendRequest(request.value,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)!=FALSE,"HTTPS-запрос");
    active();check(WinHttpReceiveResponse(request.value,nullptr)!=FALSE,"HTTPS-ответ");
    DWORD status=0,size=sizeof(status);check(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX)!=FALSE,"код HTTP");
    if(status!=200)throw std::runtime_error("DVB: HTTP "+std::to_string(status)+" · перенаправления запрещены");
    wchar_t mime[256]{};size=sizeof(mime);check(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,mime,&size,WINHTTP_NO_HEADER_INDEX)!=FALSE,"тип ответа");
    std::wstring_view type(mime);type=type.substr(0,type.find(L';'));while(!type.empty()&&type.back()==L' ')type.remove_suffix(1);if(type!=L"text/plain"&&type!=L"application/octet-stream")throw std::runtime_error("DVB: сервер не вернул текстовый каталог");
    constexpr std::size_t limit=8*1024*1024;std::string bytes;std::array<char,32768> buffer{};
    while(true){active();DWORD got=0;check(WinHttpReadData(request.value,buffer.data(),static_cast<DWORD>(buffer.size()),&got)!=FALSE,"чтение каталога");if(!got)break;if(got>limit-bytes.size())throw std::runtime_error("DVB: каталог больше 8 МБ");bytes.append(buffer.data(),got);}
    active();if(!bytes.starts_with("eDVB services /4/"))throw std::runtime_error("DVB: ожидается lamedb v4");auto parsed=parse_dish_text(bytes);if(raw)*raw=std::move(bytes);return parsed;
}
}
DishCatalog download_dish_catalog(std::stop_token stop,std::string* raw){return load(L"raw.githubusercontent.com",443,L"/openatv/enigma2-plugin-settings-defaultsat/master/etc/enigma2/lamedb",stop,raw);}
DishCatalog download_dish_catalog_fixture(unsigned short port,std::stop_token stop){if(port<1024)throw std::invalid_argument("DVB: неверный fixture порт");return load(L"127.0.0.1",port,L"/lamedb",stop);}
}
