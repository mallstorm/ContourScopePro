#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include "contour/batch.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Socket{SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
std::string mac_string(const unsigned char* p,std::size_t len){
    std::ostringstream s;s<<std::uppercase<<std::hex<<std::setfill('0');
    for(std::size_t i=0;i<len;++i){if(i)s<<':';s<<std::setw(2)<<static_cast<unsigned>(p[i]);}return s.str();
}
std::string address_text(const SOCKADDR_INET& addr){
    wchar_t buffer[NI_MAXHOST]{};const int length=addr.si_family==AF_INET?sizeof(sockaddr_in):sizeof(sockaddr_in6);
    if(GetNameInfoW(reinterpret_cast<const sockaddr*>(&addr),length,buffer,NI_MAXHOST,nullptr,0,NI_NUMERICHOST))return {};return utf8(buffer);
}
std::string neighbor_state(NL_NEIGHBOR_STATE state){
    switch(state){
    case NlnsReachable:return "достижим по данным Windows";
    case NlnsStale:return "устаревшая запись";
    case NlnsDelay:return "ожидает проверки";
    case NlnsProbe:return "Windows проверяет доступность";
    case NlnsPermanent:return "постоянная запись";
    case NlnsUnreachable:return "недостижим по данным Windows";
    case NlnsIncomplete:return "не завершено";
    default:return "неизвестное состояние";
    }
}
Report initial(std::string name,std::string target,const std::string& route){
    Report r;r.title=std::move(name);r.target=std::move(target);r.route=route;r.started=utc_now();r.state=TaskState::running;return r;
}
void append(Report& r,const Progress& progress,Fact fact){r.facts.push_back(fact);if(progress)progress(fact);}
void failure(Report& r,const Progress& progress,const std::exception& e){append(r,progress,{"LAN","error",e.what(),0});r.state=TaskState::failed;r.result="network_error";}
bool physical_type(unsigned type){return type==IF_TYPE_ETHERNET_CSMACD||type==IF_TYPE_IEEE80211;}
bool exact_scope(const LanScope& scope){
    for(const auto& s:local_lan_scopes())if(s.interface_index==scope.interface_index&&s.source==scope.source&&s.prefix==scope.prefix&&!scope.guid.empty()&&scope.guid==s.guid)return true;return false;
}
bool onlink(const LanScope& scope,const std::string& ip){
    if(!lan_scope_contains(scope,ip)||scope.guid.empty()||network_interface_guid(scope.interface_index)!=scope.guid)return false;
    SOCKADDR_INET source{},destination{},selected{};source.Ipv4.sin_family=destination.Ipv4.sin_family=AF_INET;
    source.Ipv4.sin_addr.S_un.S_addr=htonl(Subnet4::ip(scope.source));destination.Ipv4.sin_addr.S_un.S_addr=htonl(Subnet4::ip(ip));
    MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,scope.interface_index,&source,&destination,0,&route,&selected)!=NO_ERROR)return false;
    return route.InterfaceIndex==scope.interface_index&&selected.si_family==AF_INET&&selected.Ipv4.sin_addr.S_un.S_addr==source.Ipv4.sin_addr.S_un.S_addr&&route.NextHop.si_family==AF_INET&&route.NextHop.Ipv4.sin_addr.S_un.S_addr==0;
}
Fact tcp_probe(const std::string& target,unsigned short port,const std::optional<LanScope>& scope,std::stop_token stop){
    const std::string label="TCP "+std::to_string(port);auto started=std::chrono::steady_clock::now();
    auto outcome=[&](const std::string& state,const std::string& message){return Fact{"Port",state,label+" · "+message,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()};};
    if(stop.stop_requested())return outcome("cancelled","отменён");
    const bool v6=target.find(':')!=std::string::npos;
    if(scope&&!onlink(*scope,target))return outcome("unavailable","путь больше не является выбранной локальной сетью");
    Socket socket;socket.s=::socket(v6?AF_INET6:AF_INET,SOCK_STREAM,IPPROTO_TCP);if(socket.s==INVALID_SOCKET)return outcome("error","Winsock "+std::to_string(WSAGetLastError()));
    sockaddr_storage remote{};int size=0;auto text=wide(target);
    if(v6){auto* a=reinterpret_cast<sockaddr_in6*>(&remote);a->sin6_family=AF_INET6;a->sin6_port=htons(port);if(InetPtonW(AF_INET6,text.c_str(),&a->sin6_addr)!=1)return outcome("error","некорректный IPv6");size=sizeof(*a);}
    else{auto* a=reinterpret_cast<sockaddr_in*>(&remote);a->sin_family=AF_INET;a->sin_port=htons(port);if(InetPtonW(AF_INET,text.c_str(),&a->sin_addr)!=1)return outcome("error","некорректный IPv4");size=sizeof(*a);}
    if(scope){
        sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.S_un.S_addr=htonl(Subnet4::ip(scope->source));
        if(bind(socket.s,reinterpret_cast<sockaddr*>(&local),sizeof(local))!=0)return outcome("unavailable","не удалось выбрать исходный LAN-интерфейс");
    }
    // Windows reports asynchronous connect status directly in FD_CONNECT. Use the
    // documented per-event error rather than relying on writable/exception fd sets.
    struct ConnectEvent{SOCKET socket;WSAEVENT h=WSACreateEvent();~ConnectEvent(){if(h!=WSA_INVALID_EVENT){WSAEventSelect(socket,nullptr,0);WSACloseEvent(h);}}} event{socket.s};
    if(event.h==WSA_INVALID_EVENT||WSAEventSelect(socket.s,event.h,FD_CONNECT)!=0)return outcome("error","Winsock event "+std::to_string(WSAGetLastError()));
    auto classify=[&](int e){return e==0?outcome("open","соединение установлено"):outcome(e==WSAECONNREFUSED?"closed":e==WSAETIMEDOUT?"timeout":"error","Winsock "+std::to_string(e));};
    auto r=connect(socket.s,reinterpret_cast<sockaddr*>(&remote),size);if(r==0)return classify(0);
    auto error=WSAGetLastError();if(error!=WSAEWOULDBLOCK&&error!=WSAEINPROGRESS)return classify(error);
    // A refused connection on Windows can be delivered after the initial SYN
    // retry timer. 2.5 s still bounds a 64-port scan to about 40 seconds.
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2500);
    while(std::chrono::steady_clock::now()<deadline&&!stop.stop_requested()){
        auto ready=WSAWaitForMultipleEvents(1,&event.h,FALSE,50,FALSE);
        if(ready==WSA_WAIT_FAILED)return outcome("error","Winsock "+std::to_string(WSAGetLastError()));
        if(ready==WSA_WAIT_EVENT_0){WSANETWORKEVENTS events{};if(WSAEnumNetworkEvents(socket.s,event.h,&events)!=0)return outcome("error","Winsock "+std::to_string(WSAGetLastError()));
            if(events.lNetworkEvents&FD_CONNECT)return classify(events.iErrorCode[FD_CONNECT_BIT]);}
    }
    return stop.stop_requested()?outcome("cancelled","отменён"):outcome("timeout","ответ не получен; фильтрация не доказана");
}
}
bool lan_endpoint_onlink(const LanScope& scope,const std::string& ip)noexcept{try{return scope.hardware&&exact_scope(scope)&&onlink(scope,ip);}catch(...){return false;}}
std::vector<LanScope> local_lan_scopes(){
    std::vector<LanScope> result;std::set<std::pair<unsigned,std::string>> known;
    // Read Windows route/interface tables only. No packet is sent to establish ordering.
    std::map<unsigned,std::uint64_t> defaults;PMIB_IPFORWARD_TABLE2 table=nullptr;if(GetIpForwardTable2(AF_INET,&table)==NO_ERROR&&table){
        for(ULONG i=0;i<table->NumEntries;++i){const auto& row=table->Table[i];if(row.DestinationPrefix.PrefixLength!=0||row.DestinationPrefix.Prefix.si_family!=AF_INET||row.NextHop.si_family!=AF_INET||row.NextHop.Ipv4.sin_addr.S_un.S_addr==0)continue;MIB_IPINTERFACE_ROW iface{};InitializeIpInterfaceEntry(&iface);iface.Family=AF_INET;iface.InterfaceIndex=row.InterfaceIndex;const std::uint64_t metric=static_cast<std::uint64_t>(row.Metric)+(GetIpInterfaceEntry(&iface)==NO_ERROR?iface.Metric:0);auto [it,added]=defaults.emplace(row.InterfaceIndex,metric);if(!added)it->second=std::min(it->second,metric);}
        FreeMibTable(table);
    }
    unsigned egress=0;SOCKADDR_INET destination{},source{};destination.Ipv4.sin_family=AF_INET;destination.Ipv4.sin_addr.S_un.S_addr=htonl(0xcb007101u);MIB_IPFORWARD_ROW2 best{};if(GetBestRoute2(nullptr,0,nullptr,&destination,0,&best,&source)==NO_ERROR)egress=best.InterfaceIndex; // TEST-NET-3 route lookup only.
    for(const auto& adapter:local_adapters()){
        if(!adapter.up||!adapter.index||!physical_type(adapter.type))continue;
        MIB_IF_ROW2 info{};info.InterfaceIndex=adapter.index;const bool hardware=GetIfEntry2(&info)==NO_ERROR&&info.InterfaceAndOperStatusFlags.HardwareInterface!=0;
        std::istringstream addresses(adapter.addresses);std::string token;
        while(addresses>>token){if(token.find(':')!=std::string::npos||token.find('/')==std::string::npos)continue;
            try{auto net=Subnet4::parse(token);LanScope scope{adapter.name,Subnet4::text(net.address),net.prefix,adapter.index};scope.guid=network_interface_guid(adapter.index);if(scope.guid.empty())continue;(void)lan_scan_subnet(scope);scope.hardware=hardware;scope.gateway=!adapter.gateway.empty();scope.egress=adapter.index==egress;if(auto route=defaults.find(adapter.index);route!=defaults.end())scope.default_metric=route->second;
                if(known.emplace(adapter.index,scope.source).second)result.push_back(std::move(scope));}
            catch(const std::exception&){}
        }
    }
    prioritize_lan_scopes(result);if(result.size()>32)result.resize(32);return result;
}
std::string router_local_source(const std::string& host){
    auto ip=Subnet4::ip(host);
    if(Subnet4::text(ip)!=host)throw std::invalid_argument("Нужен канонический IPv4");
    if(host=="127.0.0.1")return host;
    if(!private_lan_ipv4(ip))throw std::invalid_argument("Только собственная частная LAN");
    auto scopes=local_lan_scopes();SOCKADDR_INET dest{},selected{};dest.Ipv4.sin_family=AF_INET;dest.Ipv4.sin_addr.S_un.S_addr=htonl(ip);
    MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,0,nullptr,&dest,0,&route,&selected)!=NO_ERROR||selected.si_family!=AF_INET||route.NextHop.si_family!=AF_INET||route.NextHop.Ipv4.sin_addr.S_un.S_addr!=0)throw std::runtime_error("Роутер не находится в текущей локальной сети");
    auto source=Subnet4::text(ntohl(selected.Ipv4.sin_addr.S_un.S_addr));unsigned matches=0;
    for(const auto& scope:scopes)if(scope.source==source){if(scope.interface_index!=route.InterfaceIndex||!onlink(scope,host))throw std::runtime_error("Неоднозначный локальный адрес");++matches;}
    if(matches!=1)throw std::runtime_error("Локальный интерфейс роутера не подтверждён");
    return source;
}
Report diagnose_neighbors(const std::string& route,std::stop_token stop,Progress progress){
    auto r=initial("Соседи LAN","local://neighbors",route);
    try{
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";r.finished=utc_now();return r;}
        Wsa wsa;PMIB_IPNET_TABLE2 table=nullptr;auto error=GetIpNetTable2(AF_UNSPEC,&table);
        struct Free{void* p;~Free(){if(p)FreeMibTable(p);}} free{table};
        if(error==ERROR_NOT_FOUND||error==ERROR_NO_DATA){append(r,progress,{"LAN","observed","В таблице ARP/ND пока нет известных соседей",0});}
        else if(error!=NO_ERROR||!table)throw std::runtime_error("GetIpNetTable2: Windows "+std::to_string(error));
        else{
            std::map<unsigned,bool> eligible;std::size_t count=0;
            const auto budget=std::min<ULONG>(table->NumEntries,4096);
            for(ULONG i=0;i<budget&&count<256&&!stop.stop_requested();++i){
                const auto& row=table->Table[i];auto it=eligible.find(row.InterfaceIndex);
                if(it==eligible.end()){MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=row.InterfaceIndex;bool valid=GetIfEntry2(&adapter)==NO_ERROR&&physical_type(adapter.Type)&&adapter.OperStatus==IfOperStatusUp;it=eligible.emplace(row.InterfaceIndex,valid).first;}
                if(!it->second||!row.PhysicalAddressLength||row.PhysicalAddressLength>sizeof(row.PhysicalAddress)||(row.PhysicalAddress[0]&1))continue;
                auto ip=address_text(row.Address);if(ip.empty())continue;
                append(r,progress,{"Neighbor","observed",ip+" · "+mac_string(row.PhysicalAddress,row.PhysicalAddressLength)+" · интерфейс #"+std::to_string(row.InterfaceIndex)+" · "+neighbor_state(row.State),0});++count;
            }
            append(r,progress,{"LAN","observed","Записей: "+std::to_string(count)+(count>=256||table->NumEntries>budget?" · показана ограниченная выборка":"")+" · это кэш ARP/ND, не полный активный поиск",0});
        }
        r.state=stop.stop_requested()?TaskState::cancelled:TaskState::completed;r.result=stop.stop_requested()?"Отменено":"passive_snapshot";
    }catch(const std::exception& e){failure(r,progress,e);}r.finished=utc_now();return r;
}
Report discover_lan(const LanScope& scope,const std::string& route,std::stop_token stop,Progress progress){
    auto r=initial("Обнаружение LAN","local://lan/"+scope.source,route);
    try{
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";r.finished=utc_now();return r;}
        if(!exact_scope(scope))throw std::runtime_error("Выбранный локальный интерфейс изменился");
        auto targets=lan_scan_targets(scope);r.units_total=targets.size();
        Wsa wsa;std::atomic_size_t next{0},done{0},found{0},skipped{0};std::mutex lock;std::atomic_bool worker_error{false};
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(90);
        auto work=[&](std::stop_token child){
            try{while(!stop.stop_requested()&&!child.stop_requested()&&std::chrono::steady_clock::now()<deadline){
                auto i=next.fetch_add(1);if(i>=targets.size())break;const auto& ip=targets[i];
                if(!onlink(scope,ip))++skipped;
                else{
                    ULONG physical[2]{},length=sizeof physical;
                    auto result=SendARP(htonl(Subnet4::ip(ip)),htonl(Subnet4::ip(scope.source)),physical,&length);
                    if(result==NO_ERROR&&length==6){
                        auto mac=mac_string(reinterpret_cast<const unsigned char*>(physical),length);
                        std::lock_guard guard(lock);append(r,progress,{"Neighbor","observed",ip+" · "+mac+" · интерфейс #"+std::to_string(scope.interface_index)+" · ARP/кэш Windows, доступность сервисов не проверена",0});++found;
                    }
                }
                auto n=done.fetch_add(1)+1;if(n%16==0||n==targets.size()){std::lock_guard guard(lock);append(r,progress,{"LAN","observed","Проверено "+std::to_string(n)+" / "+std::to_string(targets.size()),0});}
            }}catch(...){worker_error=true;}
        };
        std::vector<std::jthread> workers;for(std::size_t i=0;i<std::min<std::size_t>(8,targets.size());++i)workers.emplace_back(work);for(auto& thread:workers)thread.join();
        r.units_done=done.load();append(r,progress,{"LAN","observed","MAC получен: "+std::to_string(found.load())+" · рассмотрено "+std::to_string(done.load())+"/"+std::to_string(targets.size())+" · маршрут изменён/пропущено: "+std::to_string(skipped.load())+" · отсутствие ARP-ответа не доказывает, что устройства нет",0});
        r.state=stop.stop_requested()?TaskState::cancelled:worker_error?TaskState::failed:TaskState::completed;
        r.result=stop.stop_requested()?"Отменено":worker_error?"network_error":done<targets.size()?"partial_scan":"lan_scan";
    }catch(const std::exception& e){failure(r,progress,e);}r.finished=utc_now();return r;
}
Report diagnose_ports(const std::string& target,const std::vector<unsigned short>& ports,const std::string& route,std::stop_token stop,Progress progress,const std::optional<LanScope>& approved_scope){
    auto r=initial("Проверка TCP-портов","local://ports/"+target,route);
    try{
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";r.finished=utc_now();return r;}
        std::set<unsigned short> unique(ports.begin(),ports.end());if(ports.empty()||ports.size()>64||unique.size()!=ports.size()||unique.contains(0))throw std::invalid_argument("Не более 64 разных TCP-портов");
        std::optional<LanScope> scope;
        if(approved_scope){if(!lan_guided_target(*approved_scope,target)||!exact_scope(*approved_scope)||!onlink(*approved_scope,target))throw std::runtime_error("Выбранная физическая LAN или адрес больше не подтверждены");scope=*approved_scope;}
        else if(!is_loopback_literal(target)){
            for(const auto& s:local_lan_scopes())if(lan_scope_contains(s,target)&&onlink(s,target)){if(scope)throw std::runtime_error("Несколько подходящих интерфейсов. Уточните локальный маршрут");scope=s;}
            if(!scope)throw std::runtime_error("Проверяются только localhost и адрес выбранной приватной IPv4 LAN");
        }
        Wsa wsa;r.units_total=ports.size();std::atomic_size_t next{0},done{0};std::mutex lock;std::atomic_bool error{false};
        auto work=[&](std::stop_token child){try{while(!stop.stop_requested()&&!child.stop_requested()){
            auto i=next.fetch_add(1);if(i>=ports.size())break;auto f=tcp_probe(target,ports[i],scope,stop);if(f.state=="cancelled")break;
            std::lock_guard guard(lock);append(r,progress,std::move(f));++done;
        }}catch(...){error=true;}};
        std::vector<std::jthread> workers;for(std::size_t i=0;i<std::min<std::size_t>(4,ports.size());++i)workers.emplace_back(work);for(auto& thread:workers)thread.join();
        r.units_done=done.load();r.state=stop.stop_requested()?TaskState::cancelled:error?TaskState::failed:TaskState::completed;r.result=stop.stop_requested()?"Отменено":error?"network_error":"port_scan";
        append(r,progress,{"LAN","observed","Проверено TCP-портов: "+std::to_string(done.load())+"/"+std::to_string(ports.size())+" · без определения версии, паролей и прикладных команд",0});
    }catch(const std::exception& e){failure(r,progress,e);}r.finished=utc_now();return r;
}
Report diagnose_exposure(const ExposureTarget& target,const std::vector<unsigned short>& ports,const std::string& route,std::stop_token stop,Progress progress){
    Report r=initial("Доступ извне · текущая сеть",target.host,route+" · внешний источник не подтверждён");
    try{
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";r.finished=utc_now();return r;}
        auto canonical=parse_exposure_target(target.host);
        if(canonical.literal!=target.literal||canonical.local_control!=target.local_control)throw std::invalid_argument("Некорректная цель");
        std::set<unsigned short> unique(ports.begin(),ports.end());if(ports.empty()||ports.size()>64||unique.size()!=ports.size()||unique.contains(0))throw std::invalid_argument("Не более 64 разных TCP-портов");
        auto ips=exposure_addresses(canonical,canonical.literal?std::vector<std::string>{}:resolve_source_host(canonical.host,stop),ports.size());
        if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";r.finished=utc_now();return r;}
        r.units_total=ips.size()*ports.size();
        append(r,progress,{"Источник","observed",canonical.local_control?"Loopback · только локальный контроль":"Текущий маршрут Windows; внешний независимый источник не подтверждён",0});
        Wsa wsa;std::atomic_size_t next{0},completed{0},open{0};std::mutex lock;std::atomic_bool error{false};
        auto work=[&](std::stop_token child){try{while(!stop.stop_requested()&&!child.stop_requested()){
            auto i=next.fetch_add(1);if(i>=r.units_total)break;const auto& ip=ips[i/ports.size()];auto f=tcp_probe(ip,ports[i%ports.size()],std::nullopt,stop);if(f.state=="cancelled")break;
            f.detail=ip+" · "+f.detail;std::lock_guard guard(lock);if(f.state=="open")++open;append(r,progress,std::move(f));++completed;
        }}catch(...){error=true;}};
        std::vector<std::jthread> workers;for(std::size_t i=0;i<std::min<std::size_t>(4,r.units_total);++i)workers.emplace_back(work);for(auto& thread:workers)thread.join();
        r.units_done=completed.load();r.state=stop.stop_requested()?TaskState::cancelled:error?TaskState::failed:TaskState::completed;
        r.result=stop.stop_requested()?"Отменено":error?"network_error":"exposure_current_network";
        append(r,progress,{"Итог","observed","TCP доступно с текущей точки: "+std::to_string(open.load())+"/"+std::to_string(r.units_done)+". Доступ из интернета не подтверждён; тайм-аут не доказывает закрытие или блокировку.",0});
    }catch(const std::exception& e){if(stop.stop_requested()){r.state=TaskState::cancelled;r.result="Отменено";}else failure(r,progress,e);}
    r.finished=utc_now();return r;
}
Report diagnose_multicast(const LanScope& scope,const std::vector<MulticastEndpoint>& groups,const std::string& route,std::stop_token stop,Progress progress){
    Report r=initial("Локальное multicast IPTV",scope.source,route);
    try{
        if(groups.empty()||groups.size()>32||!exact_scope(scope))throw std::invalid_argument("Выберите текущий физический IPv4 интерфейс и до 32 групп");
        Wsa wsa;std::size_t ok=0,seen=0,joined=0;
        // One group at a time; each owned socket is closed even on cancellation.
        for(const auto& raw:groups){
            if(stop.stop_requested())break;const auto ep=parse_multicast_url(raw.string());
            const auto started=std::chrono::steady_clock::now();Socket sock;sock.s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
            std::string detail=ep.string();std::uint64_t bytes=0,clear_bytes=0,packets=0;
            auto failed=[&](const char* what){append(r,progress,{"Multicast","error",detail+" · "+what+" ("+std::to_string(WSAGetLastError())+")",0});};
            if(sock.s==INVALID_SOCKET){failed("сокет");continue;}BOOL exclusive=TRUE;
            if(setsockopt(sock.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive))==SOCKET_ERROR){failed("параметр сокета");continue;}
            sockaddr_in local{};local.sin_family=AF_INET;local.sin_port=htons(ep.port);local.sin_addr.s_addr=htonl(INADDR_ANY);
            if(bind(sock.s,reinterpret_cast<const sockaddr*>(&local),sizeof(local))==SOCKET_ERROR){failed("порт занят или недоступен");continue;}
            ip_mreq membership{};membership.imr_multiaddr.s_addr=htonl(Subnet4::ip(ep.group));membership.imr_interface.s_addr=htonl(Subnet4::ip(scope.source));
            if(setsockopt(sock.s,IPPROTO_IP,IP_ADD_MEMBERSHIP,reinterpret_cast<const char*>(&membership),sizeof(membership))==SOCKET_ERROR){failed("не удалось вступить в группу");continue;}
            // IP_PKTINFO verifies both destination group and incoming physical interface; never mistake another UDP sender for IPTV.
            DWORD enabled=1;if(setsockopt(sock.s,IPPROTO_IP,IP_PKTINFO,reinterpret_cast<const char*>(&enabled),sizeof(enabled))==SOCKET_ERROR){failed("нет сведений о входном интерфейсе");continue;}
            GUID guid=WSAID_WSARECVMSG;LPFN_WSARECVMSG receive=nullptr;DWORD size=0;
            if(WSAIoctl(sock.s,SIO_GET_EXTENSION_FUNCTION_POINTER,&guid,sizeof(guid),&receive,sizeof(receive),&size,nullptr,nullptr)==SOCKET_ERROR||!receive){failed("WSARecvMsg недоступен");continue;}
            u_long nonblock=1;if(ioctlsocket(sock.s,FIONBIO,&nonblock)==SOCKET_ERROR){failed("не удалось настроить приём");continue;}
            ++joined;
            const auto wait=groups.size()==1?std::chrono::seconds(5):std::chrono::seconds(2);
            std::array<unsigned char,65536> buffer{};bool broken=false;
            while(!stop.stop_requested()&&std::chrono::steady_clock::now()-started<wait&&packets<64){
                fd_set rs;FD_ZERO(&rs);FD_SET(sock.s,&rs);timeval timeout{0,100000};
                auto ready=select(0,&rs,nullptr,nullptr,&timeout);if(ready<0){broken=true;break;}if(!ready)continue;
                WSABUF data{static_cast<ULONG>(buffer.size()),reinterpret_cast<char*>(buffer.data())};
                alignas(WSACMSGHDR) std::array<char,128> control{};WSAMSG msg{};msg.lpBuffers=&data;msg.dwBufferCount=1;msg.Control={static_cast<ULONG>(control.size()),control.data()};DWORD got=0;
                if(receive(sock.s,&msg,&got,nullptr,nullptr)==SOCKET_ERROR){if(WSAGetLastError()==WSAEWOULDBLOCK)continue;broken=true;break;}
                bool match=false;for(auto* cm=WSA_CMSG_FIRSTHDR(&msg);cm;cm=WSA_CMSG_NXTHDR(&msg,cm)){
                    if(cm->cmsg_level==IPPROTO_IP&&cm->cmsg_type==IP_PKTINFO&&cm->cmsg_len>=WSA_CMSG_LEN(sizeof(IN_PKTINFO))){
                        IN_PKTINFO info{};std::memcpy(&info,WSA_CMSG_DATA(cm),sizeof(info));match=info.ipi_addr.s_addr==membership.imr_multiaddr.s_addr&&info.ipi_ifindex==scope.interface_index;
                    }
                }
                if(!match||!got||got>buffer.size()||(msg.dwFlags&(MSG_TRUNC|MSG_CTRUNC)))continue;
                ++packets;bytes+=got;clear_bytes+=multicast_ts_payload({buffer.data(),got},ep.rtp).size();
            }
            setsockopt(sock.s,IPPROTO_IP,IP_DROP_MEMBERSHIP,reinterpret_cast<const char*>(&membership),sizeof(membership));
            if(packets)++seen;if(clear_bytes)++ok;
            auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
            append(r,progress,{"Multicast",clear_bytes?"ok":packets?"warning":"unknown",detail+" · "+(broken?"ошибка приёма; ":"")+std::to_string(packets)+" пакетов, "+std::to_string(bytes)+" Б; "+std::to_string(clear_bytes)+" Б проверенных MPEG-TS",elapsed});
        }
        r.state=stop.stop_requested()?TaskState::cancelled:joined?TaskState::completed:TaskState::failed;r.result=ok?"multicast_ts":seen?"multicast_datagrams":joined?"multicast_no_data":"network_error";
        append(r,progress,{"Итог",ok?"ok":"warning","TS подтверждён: "+std::to_string(ok)+"/"+std::to_string(groups.size())+" групп; UDP наблюдался: "+std::to_string(seen)+". Отсутствие данных не доказывает блокировку.",0});
    }catch(const std::exception& e){failure(r,progress,e);}
    r.finished=utc_now();return r;
}
}
