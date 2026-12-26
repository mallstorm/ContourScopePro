#include "contour/profile_scan_win.hpp"
#include "contour/platform.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <chrono>
#include <thread>
#include <array>
#include <stdexcept>
namespace contour {
namespace {
struct Internet {HINTERNET h{};explicit Internet(HINTERNET x):h(x){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
struct SecretWide {std::wstring s;~SecretWide(){if(!s.empty())SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));}};
[[noreturn]] void fail(const char* stage){auto code=GetLastError();throw std::runtime_error(std::string(stage)+" (Windows "+std::to_string(code)+")");}
struct Cancelled{};
}
ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){
    ProfileHealth result;
    try{
        if(expected_status<100||expected_status>599||marker.size()>256)throw std::invalid_argument("Недопустимый критерий проверки");
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};};
        check();NativeGateway gateway;gateway.start(exe,profile,GatewayIngress::http);
        while(true){check();auto state=gateway.poll();if(state==GatewayPhase::listening)break;if(state==GatewayPhase::error)throw std::runtime_error(gateway.error());std::this_thread::sleep_for(std::chrono::milliseconds(50));}
        auto proxy=L"127.0.0.1:"+std::to_wstring(gateway.port());
        Internet session(WinHttpOpen(L"ContourScopePro/Windows health",WINHTTP_ACCESS_TYPE_NAMED_PROXY,proxy.c_str(),L"<-loopback>",0));
        if(!session.h)fail("Проверочный HTTP шлюз");
        if(!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))fail("Тайм-аут проверки");
        auto host=wide(target.host),path=wide(target.path);
        Internet connection(WinHttpConnect(session.h,host.c_str(),target.port,0));if(!connection.h)fail("Подключение");
        Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,target.secure()?WINHTTP_FLAG_SECURE:0));
        if(!request.h)fail("Запрос");
        wchar_t bypass[]=L"<-loopback>";WINHTTP_PROXY_INFO explicit_proxy{WINHTTP_ACCESS_TYPE_NAMED_PROXY,proxy.data(),bypass};
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_PROXY,&explicit_proxy,sizeof(explicit_proxy)))fail("Явный проверочный прокси");
        DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS,autologon=WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags))||!WinHttpSetOption(request.h,WINHTTP_OPTION_AUTOLOGON_POLICY,&autologon,sizeof(autologon)))fail("Настройки проверочного запроса");
        SecretWide user{wide(gateway.user())},password{wide(gateway.password())};
        if(!WinHttpSetCredentials(request.h,WINHTTP_AUTH_TARGET_PROXY,WINHTTP_AUTH_SCHEME_BASIC,user.s.c_str(),password.s.c_str(),nullptr))fail("Аутентификация локального шлюза");
        const auto start=std::chrono::steady_clock::now();
        check();if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Проверочный шлюз остановился");
        if(!WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0))fail("Подключение через сервер");
        check();if(!WinHttpReceiveResponse(request.h,nullptr))fail("Ответ через сервер");
        check();
        WINHTTP_CONNECTION_INFO peer{};peer.cbSize=sizeof(peer);DWORD peer_size=sizeof(peer);
        if(!WinHttpQueryOption(request.h,WINHTTP_OPTION_CONNECTION_INFO,&peer,&peer_size))fail("Не удалось подтвердить TCP-маршрут");
        const auto* remote=reinterpret_cast<const sockaddr_in*>(&peer.RemoteAddress);
        if(remote->sin_family!=AF_INET||remote->sin_addr.s_addr!=htonl(INADDR_LOOPBACK)||ntohs(remote->sin_port)!=gateway.port())throw std::runtime_error("Ответ получен не через проверочный шлюз");
        DWORD status=0,n=sizeof(status);
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))fail("Код HTTP");
        result.http_code=static_cast<int>(status);result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        if(status!=static_cast<DWORD>(expected_status)){result.state=ProfileHealthState::unexpected_http;result.detail="HTTP "+std::to_string(status)+" вместо "+std::to_string(expected_status);return result;}
        if(!marker.empty()){
            std::string body;std::array<char,4096> chunk{};
            while(body.size()<65536&&body.find(marker)==std::string::npos){
                check();if(std::chrono::steady_clock::now()-start>std::chrono::seconds(15))throw std::runtime_error("Тайм-аут тела ответа");
                DWORD got=0;if(!WinHttpReadData(request.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got))fail("Чтение ответа");if(!got)break;body.append(chunk.data(),got);
            }
            if(body.find(marker)==std::string::npos){result.state=ProfileHealthState::unexpected_http;result.detail="Маркер ответа не получен";return result;}
        }
        check();if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Проверочный шлюз остановился");
        result.state=ProfileHealthState::reachable;result.detail=target.secure()?"HTTPS подтверждён":"HTTP подтверждён";
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=ProfileHealthState::unavailable;result.detail=e.what();}
    return result;
}
}
