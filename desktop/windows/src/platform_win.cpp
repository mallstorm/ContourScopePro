#include "contour/platform.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <netioapi.h>
#include <winhttp.h>
#include "optional_wlan_win.hpp"
#include <memory>
#include <sstream>
#include <stdexcept>
#if defined(__MINGW32__)
// Present in Windows 8+ and the import library; missing from this MinGW header.
extern "C" WINSOCK_API_LINKAGE int WSAAPI GetAddrInfoExCancel(LPHANDLE handle);
#endif
#include <algorithm>
#include <atomic>
#include <array>
#include <cstring>
#include <cstddef>
namespace contour {
std::wstring wide(const std::string& s) {
    if(s.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0);
    if(!n)throw std::invalid_argument("Invalid UTF-8");
    std::wstring w(static_cast<std::size_t>(n),0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),w.data(),n);return w;
}
std::string utf8(const std::wstring& w) {
    if(w.empty())return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),nullptr,0,nullptr,nullptr);
    if(!n)throw std::invalid_argument("Invalid UTF-16");
    std::string s(static_cast<std::size_t>(n),0);
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,w.data(),static_cast<int>(w.size()),s.data(),n,nullptr,nullptr);return s;
}
namespace {
struct Wsa { Wsa(){WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("WSAStartup failed");}~Wsa(){WSACleanup();} };
std::string numeric(const sockaddr* addr,int len) {
    wchar_t out[NI_MAXHOST]{};
    if(GetNameInfoW(addr,len,out,NI_MAXHOST,nullptr,0,NI_NUMERICHOST))return "[address unavailable]";
    return utf8(out);
}
std::string error_text(DWORD code) {
    // Numeric errors avoid inadvertently logging a URL or credential from OS messages.
    return "Windows error "+std::to_string(code);
}
struct Internet {
    HINTERNET h{};
    explicit Internet(HINTERNET v):h(v){}
    ~Internet(){if(h)WinHttpCloseHandle(h);}
    Internet(const Internet&)=delete;
};
struct Socket {SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
struct AsyncLookup {
    WSAOVERLAPPED overlapped{};
    PADDRINFOEXW result=nullptr;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::atomic<int> references{2},error{WSA_IO_PENDING};
    AsyncLookup(){if(!event)throw std::runtime_error("Cannot create DNS completion event");}
    ~AsyncLookup(){if(result)FreeAddrInfoExW(result);if(event)CloseHandle(event);}
    void release(){if(--references==0)delete this;}
};
void CALLBACK lookup_complete(DWORD error,DWORD,LPWSAOVERLAPPED overlapped) {
    auto* lookup=reinterpret_cast<AsyncLookup*>(overlapped);
    lookup->error.store(static_cast<int>(error),std::memory_order_release);
    SetEvent(lookup->event);lookup->release();
}
struct LookupOwner {
    AsyncLookup* query=new AsyncLookup;
    HANDLE cancel=nullptr;
    ~LookupOwner(){
        if(query->error.load(std::memory_order_acquire)==WSA_IO_PENDING&&cancel)GetAddrInfoExCancel(&cancel);
        query->release();
    }
};
struct Cancelled {};
}

std::vector<std::string> resolve_source_host(const std::string& host,std::stop_token stop){
    if(host.empty()||host.size()>253||stop.stop_requested())throw std::runtime_error("DNS отменён");
    Wsa wsa;ADDRINFOEXW hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
    LookupOwner lookup;timeval timeout{5,0};
    const auto name=wide(host+"."); // fully qualified query, no DNS local search suffix
    auto code=GetAddrInfoExW(name.c_str(),nullptr,NS_DNS,nullptr,&hints,&lookup.query->result,&timeout,&lookup.query->overlapped,lookup_complete,&lookup.cancel);
    if(code!=WSA_IO_PENDING)lookup_complete(static_cast<DWORD>(code),0,&lookup.query->overlapped);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(WaitForSingleObject(lookup.query->event,50)==WAIT_TIMEOUT){
        if(stop.stop_requested())throw std::runtime_error("DNS отменён");
        if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("DNS: время ожидания истекло");
    }
    if(stop.stop_requested())throw std::runtime_error("DNS отменён");
    code=lookup.query->error.load(std::memory_order_acquire);
    if(code!=0)throw std::runtime_error("DNS: "+error_text(static_cast<DWORD>(code)));
    std::vector<std::string> addresses;
    for(auto* a=lookup.query->result;a;a=a->ai_next){
        if(addresses.size()>=64)throw std::runtime_error("DNS: превышен лимит адресов");
        if(a->ai_family!=AF_INET&&a->ai_family!=AF_INET6)throw std::runtime_error("DNS: неизвестный тип адреса");
        addresses.push_back(numeric(a->ai_addr,static_cast<int>(a->ai_addrlen)));
    }
    return addresses;
}

std::vector<Adapter> local_adapters() {
    Wsa wsa; ULONG size=16384; std::vector<unsigned char> data(size);
    ULONG result{};
    for(int attempt=0;attempt<3;++attempt) {
        auto* first=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(data.data());
        result=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_INCLUDE_GATEWAYS,nullptr,first,&size);
        if(result!=ERROR_BUFFER_OVERFLOW)break;
        if(size>4u*1024u*1024u)throw std::runtime_error("Adapter list budget exceeded");data.resize(size);
    }
    if(result!=NO_ERROR)throw std::runtime_error("GetAdaptersAddresses: "+error_text(result));
    std::vector<Adapter> out;
    for(auto* a=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(data.data());a;a=a->Next) {
        Adapter v;v.name=a->FriendlyName?utf8(a->FriendlyName):"Adapter";v.up=a->OperStatus==IfOperStatusUp;v.index=a->IfIndex;v.type=a->IfType;v.ipv6_index=a->Ipv6IfIndex;
        for(auto* p=a->FirstUnicastAddress;p;p=p->Next) v.addresses+=numeric(p->Address.lpSockaddr,p->Address.iSockaddrLength)+"/"+std::to_string(p->OnLinkPrefixLength)+" ";
        for(auto* p=a->FirstDnsServerAddress;p;p=p->Next) v.dns+=numeric(p->Address.lpSockaddr,p->Address.iSockaddrLength)+" ";
        for(auto* p=a->FirstGatewayAddress;p;p=p->Next) v.gateway+=numeric(p->Address.lpSockaddr,p->Address.iSockaddrLength)+" ";
        out.push_back(std::move(v));
    }
    return out;
}
std::string local_connection_label() {
    unsigned route_candidates=0;bool wifi=false,ethernet=false;
    for(const auto& item:local_adapters()) {
        if(!item.up||item.gateway.empty()||item.type==IF_TYPE_SOFTWARE_LOOPBACK)continue;
        ++route_candidates;
        wifi|=item.type==IF_TYPE_IEEE80211;
        ethernet|=item.type==IF_TYPE_ETHERNET_CSMACD;
    }
    if(!route_candidates)return "Нет активного шлюза";
    if(route_candidates==1&&wifi)return "Wi-Fi";
    if(route_candidates==1&&ethernet)return "Ethernet";
    return route_candidates==1?"Сетевой интерфейс":"Интерфейсов: "+std::to_string(route_candidates);
}
std::vector<Fact> wlan_status() {
    HANDLE h{};DWORD version{};
    auto code=wlan_api().open_handle(2,&version,&h);
    if(code!=ERROR_SUCCESS)return {{"WLAN","unavailable",!wlan_api().available()?"Optional Windows WLAN component unavailable":"WLAN API: "+error_text(code),0}};
    struct Close {HANDLE h;~Close(){wlan_api().close(h,nullptr);}} close{h};
    PWLAN_INTERFACE_INFO_LIST list=nullptr;
    code=wlan_api().enumerate(h,nullptr,&list);
    if(code!=ERROR_SUCCESS)return {{"WLAN","unavailable","WlanEnumInterfaces: "+error_text(code),0}};
    struct Free {void* p;~Free(){if(p)wlan_api().free_memory(p);}} free{list};
    std::vector<Fact> out;
    for(DWORD i=0;i<list->dwNumberOfItems;++i) {
        auto& item=list->InterfaceInfo[i];std::string label=utf8(item.strInterfaceDescription);
        if(item.isState!=wlan_interface_state_connected){out.push_back({"WLAN","disconnected",label+"; no active connection",0});continue;}
        DWORD bytes=0;void* raw=nullptr;WLAN_OPCODE_VALUE_TYPE type{};
        code=wlan_api().query(h,&item.InterfaceGuid,wlan_intf_opcode_current_connection,nullptr,&bytes,&raw,&type);
        Free f{raw};
        if(code!=ERROR_SUCCESS){out.push_back({"WLAN","unavailable",label+"; "+error_text(code),0});continue;}
        const auto* attr=static_cast<WLAN_CONNECTION_ATTRIBUTES*>(raw);
        out.push_back({"WLAN","snapshot",label+"; signal quality "+std::to_string(attr->wlanAssociationAttributes.wlanSignalQuality)+
            "%; passive current-connection snapshot, not an active scan or speed measurement",0});
    }
    if(out.empty())out.push_back({"WLAN","unavailable","No WLAN interfaces; no hardware readings are fabricated",0});
    return out;
}
Report diagnose_local(std::stop_token stop,Progress progress) {
    Report r;r.title="Локальная диагностика";r.target="local://adapters";r.started=utc_now();r.state=TaskState::running;
    r.dns="Configured resolver candidates are listed per adapter, actual selected resolver is not known";
    auto add=[&](Fact f){r.facts.push_back(f);if(progress)progress(f);};
    try {
        for(const auto& a:local_adapters()) {
            if(stop.stop_requested())throw Cancelled{};
            add({"Adapter",a.up?"up":"down",a.name+" (index "+std::to_string(a.index)+")\r\nAddresses: "+a.addresses+"\r\nDNS candidates: "+a.dns+"\r\nGateway: "+a.gateway,0});
        }
        if(stop.stop_requested())throw Cancelled{};
        for(auto& f:wlan_status())add(f);
        if(stop.stop_requested())throw Cancelled{};
        r.state=TaskState::completed;r.result="passive_snapshot";
    } catch(const Cancelled&){r.state=TaskState::cancelled;r.result="Cancelled by user";}
      catch(const std::exception& e){r.state=TaskState::failed;r.result=e.what();}
    r.finished=utc_now();return r;
}

namespace {
struct IcmpHandle {HANDLE handle=INVALID_HANDLE_VALUE;~IcmpHandle(){if(handle!=INVALID_HANDLE_VALUE)IcmpCloseHandle(handle);}};
struct Echo {DWORD status=IP_REQ_TIMED_OUT,rtt=0;std::string address;};
Echo ping_once(HANDLE handle,const sockaddr_storage& destination,unsigned ttl,DWORD timeout_ms){
    alignas(std::max_align_t) std::array<unsigned char,1024> buffer{};
    char payload[32]{};IP_OPTION_INFORMATION options{};options.Ttl=static_cast<UCHAR>(ttl);
    Echo result;DWORD count=0;
    if(destination.ss_family==AF_INET){
        const auto* dest=reinterpret_cast<const sockaddr_in*>(&destination);
        count=IcmpSendEcho(handle,dest->sin_addr.S_un.S_addr,payload,sizeof(payload),&options,buffer.data(),static_cast<DWORD>(buffer.size()),timeout_ms);
        if(count){const auto* reply=reinterpret_cast<const ICMP_ECHO_REPLY*>(buffer.data());result.status=reply->Status;result.rtt=reply->RoundTripTime;
            sockaddr_in source{};source.sin_family=AF_INET;source.sin_addr.S_un.S_addr=reply->Address;result.address=numeric(reinterpret_cast<const sockaddr*>(&source),sizeof(source));}
    }else if(destination.ss_family==AF_INET6){
        sockaddr_in6 dest=*reinterpret_cast<const sockaddr_in6*>(&destination),source{};source.sin6_family=AF_INET6;
        SOCKADDR_INET selected{},target{};target.Ipv6=dest;MIB_IPFORWARD_ROW2 route{};
        if(GetBestRoute2(nullptr,0,nullptr,&target,0,&route,&selected)==NO_ERROR&&selected.si_family==AF_INET6)source=selected.Ipv6;
        count=Icmp6SendEcho2(handle,nullptr,nullptr,nullptr,&source,&dest,payload,sizeof(payload),&options,buffer.data(),static_cast<DWORD>(buffer.size()),timeout_ms);
        if(count){const auto* reply=reinterpret_cast<const ICMPV6_ECHO_REPLY*>(buffer.data());result.status=reply->Status;result.rtt=reply->RoundTripTime;
            sockaddr_in6 peer{};peer.sin6_family=AF_INET6;peer.sin6_scope_id=reply->Address.sin6_scope_id;std::memcpy(&peer.sin6_addr,reply->Address.sin6_addr,16);result.address=numeric(reinterpret_cast<const sockaddr*>(&peer),sizeof(peer));}
    }else return {IP_BAD_DESTINATION,0,{}};
    if(!count)result.status=GetLastError();return result;
}
std::vector<Fact> trace_socket(const sockaddr_storage& dest,unsigned max_hops,std::stop_token stop,const Progress& progress){
    if(max_hops>24)throw std::invalid_argument("ICMP hop limit");
    std::vector<Fact> result;auto add=[&](Fact f){result.push_back(f);if(progress)progress(f);};
    if(stop.stop_requested())return result;
    IcmpHandle icmp;icmp.handle=dest.ss_family==AF_INET?IcmpCreateFile():Icmp6CreateFile();
    if(icmp.handle==INVALID_HANDLE_VALUE){add({"Ping","unavailable","ICMP API недоступен: "+error_text(GetLastError()),0});return result;}
    const auto address=numeric(reinterpret_cast<const sockaddr*>(&dest),dest.ss_family==AF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6));
    DWORD minimum=0,answers=0,last=IP_REQ_TIMED_OUT;for(unsigned i=0;i<2&&!stop.stop_requested();++i){
        auto e=ping_once(icmp.handle,dest,128,600);last=e.status;if(e.status==IP_SUCCESS){if(!answers||e.rtt<minimum)minimum=e.rtt;++answers;}
    }
    if(stop.stop_requested())return result;
    if(answers)add({"Ping","ok",address+" · "+std::to_string(answers)+"/2 · минимум "+std::to_string(minimum)+" мс",static_cast<std::int64_t>(minimum)});
    else add({"Ping",last==IP_REQ_TIMED_OUT?"timeout":"error",address+" · 0/2"+(last==IP_REQ_TIMED_OUT?"":(" · "+error_text(last)))+"; ICMP может фильтроваться отдельно от HTTPS",0});
    bool reached=false;
    for(unsigned ttl=1;ttl<=max_hops&&!stop.stop_requested();++ttl){
        auto e=ping_once(icmp.handle,dest,ttl,500);auto prefix="Переход "+std::to_string(ttl)+": ";
        if(e.status==IP_SUCCESS){add({"Trace","reached",prefix+e.address+" · цель достигнута",e.rtt});reached=true;break;}
        if(e.status==IP_TTL_EXPIRED_TRANSIT||e.status==IP_TTL_EXPIRED_REASSEM)add({"Trace","hop",prefix+(e.address.empty()?"адрес перехода не получен":e.address),e.rtt});
        else if(e.status==IP_REQ_TIMED_OUT)add({"Trace","timeout",prefix+"нет ICMP-ответа",0});
        else add({"Trace","error",prefix+(e.address.empty()?"":e.address+" · ")+error_text(e.status),e.rtt});
    }
    if(max_hops&&!reached&&!stop.stop_requested())add({"Trace","incomplete","Цель не подтвердилась ICMP за "+std::to_string(max_hops)+" переходов. Путь HTTPS может отличаться.",0});
    return result;
}
}
std::vector<Fact> trace_ip(const std::string& literal,unsigned max_hops,std::stop_token stop,Progress progress){
    Wsa wsa;auto ip=wide(literal);sockaddr_storage dest{};
    auto* v4=reinterpret_cast<sockaddr_in*>(&dest);auto* v6=reinterpret_cast<sockaddr_in6*>(&dest);
    if(InetPtonW(AF_INET,ip.c_str(),&v4->sin_addr)==1)v4->sin_family=AF_INET;
    else if(InetPtonW(AF_INET6,ip.c_str(),&v6->sin6_addr)==1)v6->sin6_family=AF_INET6;
    else throw std::invalid_argument("ICMP requires an IP literal");
    return trace_socket(dest,max_hops,stop,progress);
}

Report diagnose(const ProbeOptions& options,std::stop_token stop,Progress progress) {
    Report r;r.title=options.blocking?"Диагностика блокировок":"Проверка сайта";r.target=redact_url(options.target.string());r.started=utc_now();r.state=TaskState::running;r.route=options.route_context;
    r.dns="Windows resolver; actual resolver server not exposed by this measurement";
    const auto start=std::chrono::steady_clock::now();
    auto check=[&] {
        if(stop.stop_requested())throw Cancelled{};
        if(std::chrono::steady_clock::now()-start>std::chrono::milliseconds(options.total_timeout_ms))throw std::runtime_error("Total diagnostic time budget exceeded");
    };
    auto add=[&](std::string stage,std::string state,std::string detail,std::chrono::steady_clock::time_point since) {
        Fact f{std::move(stage),std::move(state),std::move(detail),std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-since).count()};
        r.facts.push_back(f);if(progress)progress(f);
    };
    try {
        if(options.body_limit>2u*1024u*1024u||options.timeout_ms<100||options.timeout_ms>10000||options.redirect_limit<0||options.redirect_limit>5)
            throw std::invalid_argument("Probe budget out of range");
        Wsa wsa;check();auto since=std::chrono::steady_clock::now();
        ADDRINFOEXW hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
        LookupOwner lookup;
        timeval timeout{options.timeout_ms/1000,(options.timeout_ms%1000)*1000};
        const auto host=wide(options.target.host),port=std::to_wstring(options.target.port);
        auto code=GetAddrInfoExW(host.c_str(),port.c_str(),NS_DNS,nullptr,&hints,&lookup.query->result,&timeout,&lookup.query->overlapped,lookup_complete,&lookup.cancel);
        if(code!=WSA_IO_PENDING)lookup_complete(static_cast<DWORD>(code),0,&lookup.query->overlapped);
        const auto dns_deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(options.timeout_ms);
        while(WaitForSingleObject(lookup.query->event,50)==WAIT_TIMEOUT){
            check();
            if(std::chrono::steady_clock::now()>=dns_deadline){add("DNS","timeout","DNS response deadline exceeded",since);throw std::runtime_error("DNS timeout");}
        }
        code=lookup.query->error.load(std::memory_order_acquire);
        if(code==WSA_IO_PENDING)throw std::runtime_error("DNS completion wait failed");
        auto* raw=lookup.query->result;
        check();
        if(code!=0){add("DNS","error",error_text(static_cast<DWORD>(code)),since);throw std::runtime_error("DNS failed");}
        std::string addresses;int count=0;
        for(auto* p=raw;p&&count<16;p=p->ai_next,++count)addresses+=numeric(p->ai_addr,static_cast<int>(p->ai_addrlen))+" ";
        add("DNS","ok","A/AAAA candidates: "+addresses,since);check();since=std::chrono::steady_clock::now();
        bool connected=false;DWORD last_error=0;sockaddr_storage trace_target{};
        int attempted=0;for(auto* p=raw;p&&attempted<(options.blocking?4:16);p=p->ai_next,++attempted) {
            check();
            if(trace_target.ss_family==0&&(p->ai_family==AF_INET||p->ai_family==AF_INET6)&&p->ai_addrlen<=sizeof(trace_target))std::memcpy(&trace_target,p->ai_addr,p->ai_addrlen);
            Socket s;s.s=socket(p->ai_family,p->ai_socktype,p->ai_protocol);
            if(s.s==INVALID_SOCKET)continue;
            u_long nonblock=1;ioctlsocket(s.s,FIONBIO,&nonblock);
            int result=connect(s.s,p->ai_addr,static_cast<int>(p->ai_addrlen));
            if(result==SOCKET_ERROR && WSAGetLastError()!=WSAEWOULDBLOCK) {last_error=static_cast<DWORD>(WSAGetLastError());continue;}
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(options.timeout_ms);
            while(result!=0 && std::chrono::steady_clock::now()<deadline) {
                check();fd_set writable,errors;FD_ZERO(&writable);FD_ZERO(&errors);FD_SET(s.s,&writable);FD_SET(s.s,&errors);
                timeval tick{0,50000};
                auto ready=select(0,nullptr,&writable,&errors,&tick);
                if(ready>0){int error=0;int length=sizeof(error);getsockopt(s.s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&length);
                    if(error==0){result=0;break;}last_error=static_cast<DWORD>(error);break;}
                if(ready<0){last_error=static_cast<DWORD>(WSAGetLastError());break;}
            }
            if(result==0){connected=true;if(p->ai_addrlen<=sizeof(trace_target))std::memcpy(&trace_target,p->ai_addr,p->ai_addrlen);add("TCP","ok","Independent TCP probe to "+numeric(p->ai_addr,static_cast<int>(p->ai_addrlen))+":"+std::to_string(options.target.port),since);break;}
        }
        if(!connected)add("TCP","error",last_error?error_text(last_error):"Connect timeout",since);
        if(options.trace_network&&trace_target.ss_family){(void)trace_socket(trace_target,16,stop,[&](const Fact& f){r.facts.push_back(f);if(progress)progress(f);});}
        check();if(!connected)throw std::runtime_error("TCP failed");
        Internet session(WinHttpOpen(L"ContourScopePro/0.1",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
        if(!session.h)throw std::runtime_error("WinHttpOpen failed");
        WinHttpSetTimeouts(session.h,options.timeout_ms,options.timeout_ms,options.timeout_ms,options.timeout_ms);
        Url current=options.target;int final_code=0;std::string body;bool complete=false;
        for(int hop=0;hop<=options.redirect_limit;++hop) {
            check();const auto h=wide(current.host);const auto path=wide(current.path);
            Internet connection(WinHttpConnect(session.h,h.c_str(),current.port,0));
            if(!connection.h)throw std::runtime_error("WinHttpConnect failed");
            Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,current.secure()?WINHTTP_FLAG_SECURE:0));
            if(!request.h)throw std::runtime_error("WinHttpOpenRequest failed");
            DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            if(!WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy)))throw std::runtime_error("Cannot disable automatic redirects");
            DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
            if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))throw std::runtime_error("Cannot disable cookies/authentication");
            since=std::chrono::steady_clock::now();
            BOOL sent=WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0);
            if(!sent) {
                auto error=GetLastError();check();
                add(current.secure()?"TLS/HTTP":"HTTP","error",error_text(error)+(error==ERROR_WINHTTP_SECURE_FAILURE?"; certificate or TLS validation failed":""),since);
                throw std::runtime_error(error==ERROR_WINHTTP_TIMEOUT?"Request send timeout":"HTTPS/HTTP send failed");
            }
            check();
            if(current.secure())add("TLS","ok","Синхронная отправка HTTPS выполнена; проверка TLS и имени Schannel не отключена",since);
            else add("TLS","not_applicable","Обычный HTTP, без шифрования",since);
            since=std::chrono::steady_clock::now();
            if(!WinHttpReceiveResponse(request.h,nullptr)){auto error=GetLastError();check();if(error==ERROR_WINHTTP_SECURE_FAILURE&&current.secure())add("TLS/HTTP","error",error_text(error)+"; certificate or TLS validation failed",since);else add("HTTP","error",error_text(error)+"; запрос отправлен, ответ не получен",since);throw std::runtime_error(error==ERROR_WINHTTP_TIMEOUT?"HTTP response timeout":"HTTP response failed");}
            check();
            DWORD status=0,length=sizeof(status);
            if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&length,WINHTTP_NO_HEADER_INDEX))
                throw std::runtime_error("Cannot read HTTP status");
            final_code=static_cast<int>(status);
            add("HTTP","response","Final response at this hop: "+std::to_string(status),since);
            WINHTTP_CONNECTION_INFO info{};info.cbSize=sizeof(info);DWORD size=sizeof(info);
            if(WinHttpQueryOption(request.h,WINHTTP_OPTION_CONNECTION_INFO,&info,&size)) {
                DWORD index{};
                if(GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&info.RemoteAddress),&index)==NO_ERROR)r.interface_name="Best-route snapshot index "+std::to_string(index);
                add("Connection","observed","WinHTTP remote endpoint: "+numeric(reinterpret_cast<sockaddr*>(&info.RemoteAddress),info.RemoteAddress.ss_family==AF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6)),since);
            }
            if(status>=300&&status<=399) {
                DWORD bytes=0;WinHttpQueryHeaders(request.h,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&bytes,WINHTTP_NO_HEADER_INDEX);
                if(bytes==0||bytes>16384)break;
                std::wstring location(bytes/sizeof(wchar_t),0);
                if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,location.data(),&bytes,WINHTTP_NO_HEADER_INDEX))break;
                location.resize(wcslen(location.c_str()));
                auto next=utf8(location);
                if(next.starts_with("//"))next=current.scheme+":"+next;
                else if(next.starts_with("/"))next=current.origin()+next;
                else if(next.find("://")==std::string::npos)next=current.origin()+current.path.substr(0,current.path.find_last_of('/')+1)+next;
                Url candidate=Url::parse(next);
                if(candidate.origin()!=options.target.origin()){add("Redirect","blocked","Cross-origin redirect requires a separate confirmed target; no request sent",since);break;}
                if(hop==options.redirect_limit){add("Redirect","limit","Same-origin redirect limit reached",since);break;}
                add("Redirect","followed","Same-origin redirect "+std::to_string(hop+1),since);current=candidate;continue;
            }
            since=std::chrono::steady_clock::now();
            for(;;) {
                check();DWORD available=0;
                if(!WinHttpQueryDataAvailable(request.h,&available)){auto error=GetLastError();check();add("Body","error",error_text(error)+"; чтение ответа прервано",since);throw std::runtime_error("Response body read failed");}
                if(!available){complete=true;break;}
                if(available>options.body_limit-body.size()){add("Body","limit","Лимит тела ответа: "+std::to_string(options.body_limit)+" байт; данные неполные",since);break;}
                std::string chunk(available,0);DWORD read=0;
                if(!WinHttpReadData(request.h,chunk.data(),available,&read)){auto error=GetLastError();check();add("Body","error",error_text(error)+"; чтение ответа прервано",since);throw std::runtime_error("Response body read failed");}
                if(!read){complete=true;break;}
                body.append(chunk.data(),read);
            }
            add("Body",complete?"complete":"partial",std::to_string(body.size())+" bytes; response content is not stored",since);
            break;
        }
        check();
        const auto result=options.rule.evaluate(final_code,body,complete);
        r.result=status_name(result);
        add("Rule",result==PageStatus::success?"pass":"fail",r.result+"; HTTP response and rule outcome are separate facts",std::chrono::steady_clock::now());
        r.state=TaskState::completed; // A completed measurement can truthfully contain a failed availability rule.
    } catch(const Cancelled&) {r.state=TaskState::cancelled;r.result="Cancelled by user";}
      catch(const std::exception& e) {r.state=TaskState::failed;r.result=e.what();}
    if(options.blocking){Fact summary{"Assessment","observed",blocking_conclusion(r),0};r.facts.push_back(summary);if(progress)progress(summary);}
    r.finished=utc_now();return r;
}
}
