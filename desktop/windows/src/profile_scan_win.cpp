#include "contour/profile_scan_win.hpp"
#include "contour/dns_health.hpp"
#include "contour/platform.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <curl/curl.h>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <array>
namespace contour {
namespace {
struct CurlRuntime {CURLcode result=curl_global_init(CURL_GLOBAL_DEFAULT);~CurlRuntime(){if(result==CURLE_OK)curl_global_cleanup();}};
CurlRuntime& curl_runtime(){static CurlRuntime runtime;return runtime;}
struct Easy {CURL* h=curl_easy_init();~Easy(){if(h)curl_easy_cleanup(h);}Easy(const Easy&)=delete;Easy()=default;};
struct Secret {std::string s;~Secret(){if(!s.empty())SecureZeroMemory(s.data(),s.size());}};
struct RequestContext {
    std::stop_token stop;
    unsigned short port=0;
    std::string body;
    bool overflow=false,blocked_socket=false;
};
constexpr std::size_t body_limit=65536;
size_t write_body(char* ptr,size_t size,size_t count,void* context){
    auto& c=*static_cast<RequestContext*>(context);
    if(size&&count>body_limit/size){c.overflow=true;return 0;}
    const auto bytes=size*count;
    if(bytes>body_limit-c.body.size()){c.overflow=true;return 0;}
    c.body.append(ptr,bytes);return bytes;
}
int progress(void* context,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<RequestContext*>(context)->stop.stop_requested()?1:0;}
// The networking library is incapable of opening a socket to any destination other than
// this exact private, PID-checked Xray ingress. This is enforced before connect(), not after HTTP.
curl_socket_t open_socket(void* context,curlsocktype purpose,struct curl_sockaddr* address){
    auto& c=*static_cast<RequestContext*>(context);
    if(purpose!=CURLSOCKTYPE_IPCXN||!address||address->family!=AF_INET||address->socktype!=SOCK_STREAM||address->addrlen<sizeof(sockaddr_in)){
        c.blocked_socket=true;return CURL_SOCKET_BAD;
    }
    const auto* a=reinterpret_cast<const sockaddr_in*>(&address->addr);
    if(a->sin_addr.s_addr!=htonl(INADDR_LOOPBACK)||ntohs(a->sin_port)!=c.port){c.blocked_socket=true;return CURL_SOCKET_BAD;}
    return socket(address->family,address->socktype,address->protocol);
}
template<class T>void set(CURL* h,CURLoption key,T value){if(curl_easy_setopt(h,key,value)!=CURLE_OK)throw std::runtime_error("Не удалось задать параметры проверки");}
struct Cancelled{};
}
ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){
    ProfileHealth result;
    try{
        if(expected_status<100||expected_status>599||marker.size()>256||target.host.size()>253)throw std::invalid_argument("Недопустимый критерий проверки");
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};};check();
        if(curl_runtime().result!=CURLE_OK)throw std::runtime_error("Не удалось инициализировать проверочный HTTP клиент");
        NativeGateway gateway;gateway.start(exe,profile); // standard authenticated SOCKS5; no HTTP-proxy bypass rules
        while(true){check();auto state=gateway.poll();if(state==GatewayPhase::listening)break;if(state==GatewayPhase::error)throw std::runtime_error(gateway.error());std::this_thread::sleep_for(std::chrono::milliseconds(50));}
        RequestContext context{stop,gateway.port()};Easy request;if(!request.h)throw std::runtime_error("Создание проверочного запроса");
        const auto proxy="socks5h://127.0.0.1:"+std::to_string(gateway.port()),url=target.string();
        Secret user{gateway.user()},pass{gateway.password()};
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_PROXY,proxy.c_str());set(request.h,CURLOPT_PROXYTYPE,static_cast<long>(CURLPROXY_SOCKS5_HOSTNAME));
        set(request.h,CURLOPT_NOPROXY,"");set(request.h,CURLOPT_PROXYUSERNAME,user.s.c_str());set(request.h,CURLOPT_PROXYPASSWORD,pass.s.c_str());
        set(request.h,CURLOPT_SOCKS5_AUTH,static_cast<long>(CURLAUTH_BASIC));
        set(request.h,CURLOPT_OPENSOCKETFUNCTION,open_socket);set(request.h,CURLOPT_OPENSOCKETDATA,&context);
        set(request.h,CURLOPT_PROTOCOLS_STR,"http,https");set(request.h,CURLOPT_FOLLOWLOCATION,0L);set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_CONNECTTIMEOUT_MS,4000L);set(request.h,CURLOPT_TIMEOUT_MS,9000L);set(request.h,CURLOPT_NOSIGNAL,1L);
        set(request.h,CURLOPT_WRITEFUNCTION,write_body);set(request.h,CURLOPT_WRITEDATA,&context);
        set(request.h,CURLOPT_XFERINFOFUNCTION,progress);set(request.h,CURLOPT_XFERINFODATA,&context);set(request.h,CURLOPT_NOPROGRESS,0L);
        check();if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Проверочный шлюз остановился");
        const auto start=std::chrono::steady_clock::now();const auto code=curl_easy_perform(request.h);check();
        long status=0;curl_easy_getinfo(request.h,CURLINFO_RESPONSE_CODE,&status);result.http_code=static_cast<int>(status);
        curl_off_t first_byte=0;if(curl_easy_getinfo(request.h,CURLINFO_STARTTRANSFER_TIME_T,&first_byte)==CURLE_OK&&first_byte>0)result.latency_ms=first_byte/1000;
        else result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        if(context.blocked_socket)throw std::runtime_error("Попытка соединения не через собственный шлюз заблокирована");
        if(context.overflow)throw std::runtime_error("Ответ превышает лимит проверки");
        if(code!=CURLE_OK)throw std::runtime_error(std::string("Проверка через сервер: ")+curl_easy_strerror(code));
        char* peer=nullptr;long port=0;
        if(curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&peer)!=CURLE_OK||curl_easy_getinfo(request.h,CURLINFO_PRIMARY_PORT,&port)!=CURLE_OK||!peer||std::string(peer)!="127.0.0.1"||port!=gateway.port())throw std::runtime_error("Ответ получен не через проверочный шлюз");
        if(status!=expected_status){result.state=ProfileHealthState::unexpected_http;result.detail="HTTP "+std::to_string(status)+" вместо "+std::to_string(expected_status);return result;}
        if(!marker.empty()&&context.body.find(marker)==std::string::npos){result.state=ProfileHealthState::unexpected_http;result.detail="Маркер ответа не получен";return result;}
        check();if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Проверочный шлюз остановился");
        result.state=ProfileHealthState::reachable;result.detail=target.secure()?"HTTPS подтверждён":"HTTP подтверждён";
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=ProfileHealthState::unavailable;result.detail=e.what();}
    return result;
}

DnsHealth probe_doh(const Url& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop){
    DnsHealth result;const auto started=std::chrono::steady_clock::now();
    try{
        if(!endpoint.secure())throw std::invalid_argument("DoH требует HTTPS");
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};if(std::chrono::steady_clock::now()-started>std::chrono::seconds(12))throw std::runtime_error("Истекло время проверки DoH");};check();
        auto packet=dns_wire_query(domain,type);
        struct Internet{HINTERNET h;~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;explicit Internet(HINTERNET value):h(value){}};
        auto fail=[](const char* text){throw std::runtime_error(std::string(text)+" (Windows "+std::to_string(GetLastError())+")");};
        // Native Windows HTTP/2 + Schannel; no external HTTP runtime or system proxy.
        // A system TUN can still affect the current network path.
        Internet session(WinHttpOpen(L"ContourScopePro/Windows DoH",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
        if(!session.h)fail("DoH: WinHTTP");
        if(!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))fail("DoH: тайм-аут");
        DWORD protocol=WINHTTP_PROTOCOL_FLAG_HTTP2;
        if(!WinHttpSetOption(session.h,WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL,&protocol,sizeof(protocol))){
            auto code=GetLastError();if(code!=ERROR_WINHTTP_INVALID_OPTION&&code!=ERROR_INVALID_PARAMETER)fail("DoH: не удалось включить HTTP/2");
        }
        auto name=wide(endpoint.host),path=wide(endpoint.path);
        Internet connection(WinHttpConnect(session.h,name.c_str(),endpoint.port,0));if(!connection.h)fail("DoH: подключение");
        const wchar_t* accept[]={L"application/dns-message",nullptr};
        Internet request(WinHttpOpenRequest(connection.h,L"POST",path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE));
        if(!request.h)fail("DoH: запрос");
        DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))fail("DoH: параметры");
        const wchar_t header[]=L"Content-Type: application/dns-message\r\n";
        const auto length=static_cast<DWORD>(packet.size());check();
        if(!WinHttpSendRequest(request.h,header,static_cast<DWORD>(-1L),packet.data(),length,length,0)){check();fail("DoH: отправка HTTPS");}
        check();if(!WinHttpReceiveResponse(request.h,nullptr)){check();fail("DoH: ответ HTTPS");}check();
        DWORD status=0,size=sizeof(status);if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))fail("DoH: код HTTP");
        result.http_code=static_cast<int>(status);DWORD used=0;size=sizeof(used);
        if(WinHttpQueryOption(request.h,WINHTTP_OPTION_HTTP_PROTOCOL_USED,&used,&size))result.http_protocol=(used&WINHTTP_PROTOCOL_FLAG_HTTP2)?"HTTP/2":"HTTP/1.x";
        if(status!=200)throw std::runtime_error("DoH HTTP "+std::to_string(status));
        std::array<wchar_t,256> mime{};size=static_cast<DWORD>(mime.size()*sizeof(wchar_t));
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,mime.data(),&size,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("DoH Content-Type отсутствует");
        auto content=trim(utf8(std::wstring(mime.data())));std::transform(content.begin(),content.end(),content.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});auto sep=content.find(';');if(sep!=std::string::npos)content=trim(content.substr(0,sep));
        if(content!="application/dns-message")throw std::runtime_error("Ответ не является DNS-сообщением");
        std::string body;std::array<char,4096> chunk{};
        for(;;){check();DWORD got=0;if(!WinHttpReadData(request.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got)){check();fail("DoH: чтение ответа");}
            if(!got)break;if(body.size()+got>body_limit)throw std::runtime_error("Ответ DoH превышает лимит");body.append(chunk.data(),got);}
        check();auto response=dns_wire_answer(packet,body);result.rcode=response.rcode;result.addresses=response.addresses;
        if(response.truncated||response.rcode){result.state=DnsHealthState::dns_error;result.detail=response.truncated?"DNS ответ усечён":"DNS RCODE "+std::to_string(response.rcode);}
        else if(!response.addresses){result.state=DnsHealthState::no_address;result.detail="DNS отвечает, адресов этого типа нет";}
        else {result.state=DnsHealthState::answered;result.detail="DNS ответ подтверждён, адресов: "+std::to_string(response.addresses);}
    }catch(const Cancelled&){result.state=DnsHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=stop.stop_requested()?DnsHealthState::cancelled:DnsHealthState::transport_error;result.detail=stop.stop_requested()?"Отменено":e.what();}
    result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
    if(!result.http_protocol.empty())result.detail+=" · "+result.http_protocol;
    return result;
}

}
