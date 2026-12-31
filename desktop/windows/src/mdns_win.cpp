#include "contour/mdns_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <set>
#include <stdexcept>
namespace contour {
namespace{
using Clock=std::chrono::steady_clock;
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("mDNS: Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Udp{SOCKET s=INVALID_SOCKET;~Udp(){if(s!=INVALID_SOCKET)closesocket(s);}};
bool same_scope(const LanScope& s){for(const auto& current:local_lan_scopes())if(current.source==s.source&&current.prefix==s.prefix&&current.interface_index==s.interface_index&&!s.guid.empty()&&current.guid==s.guid)return true;return false;}
std::string ip_text(const sockaddr_in& addr){char ip[INET_ADDRSTRLEN]{};if(!InetNtopA(AF_INET,const_cast<IN_ADDR*>(&addr.sin_addr),ip,sizeof(ip)))return{};return ip;}
sockaddr_in ipv4(std::string_view host,unsigned short port){
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(port);std::string copy(host);
    if(InetPtonA(AF_INET,copy.c_str(),&a.sin_addr)!=1||ip_text(a)!=copy)throw std::invalid_argument("mDNS: неверный IPv4");return a;
}
std::vector<DnsName> query_types(){
    std::vector<DnsName> out;for(auto type:{"_services._dns-sd._udp.local","_http._tcp.local","_https._tcp.local","_ssh._tcp.local","_rfb._tcp.local","_vnc._tcp.local","_rdp._tcp.local","_smb._tcp.local","_rtsp._tcp.local","_telnet._tcp.local","_mqtt._tcp.local","_mqtts._tcp.local","_secure-mqtt._tcp.local","_ipp._tcp.local","_ipps._tcp.local","_googlecast._tcp.local","_airplay._tcp.local","_raop._tcp.local","_snmp._udp.local"})out.push_back(mdns_type(type));
    return out;
}
MdnsDiscovery collect(const LanScope& scope,unsigned short port,bool fixture,std::stop_token stop,const std::function<bool()>& owner){
    auto check_owner=[&]{if(stop.stop_requested()||(owner&&!owner()))throw std::runtime_error("mDNS: отменено или локальный контекст отозван");};check_owner();
    if(!fixture&&!same_scope(scope))throw std::runtime_error("mDNS: выбранный адаптер изменился");
    if(!fixture)lan_scan_subnet(scope);
    Wsa wsa;Udp socket;socket.s=::socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(socket.s==INVALID_SOCKET)throw std::runtime_error("mDNS: не удалось создать UDP сокет");
    auto local=ipv4(fixture?"127.0.0.1":scope.source,0),target=ipv4(fixture?"127.0.0.1":"224.0.0.251",port);
    if(bind(socket.s,reinterpret_cast<sockaddr*>(&local),sizeof(local))==SOCKET_ERROR)throw std::runtime_error("mDNS: привязка адаптера не удалась");
    if(!fixture){
        DWORD ttl=255;
        if(setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&local.sin_addr),sizeof(local.sin_addr))||setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)))
            throw std::runtime_error("mDNS: не удалось выбрать исходящий локальный интерфейс");
    }
    u_long nonblocking=1;if(ioctlsocket(socket.s,FIONBIO,&nonblocking))throw std::runtime_error("mDNS: режим сокета недоступен");
    std::map<std::uint16_t,DnsName> sent;std::vector<DnsName> allowed;std::set<std::string> seen_types;
    auto send=[&](const DnsName& type){
        check_owner();
        if(!seen_types.insert(mdns_key(type)).second)return;
        if(sent.size()>=24)return;
        std::uint16_t id=0;for(int tries=0;tries<32;tries++){if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&id),sizeof(id),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("mDNS: системный генератор недоступен");if(id&&!sent.contains(id))break;id=0;}
        if(!id)throw std::runtime_error("mDNS: не удалось создать уникальный запрос");
        auto packet=mdns_ptr_query(type,id);auto n=sendto(socket.s,reinterpret_cast<const char*>(packet.data()),static_cast<int>(packet.size()),0,reinterpret_cast<const sockaddr*>(&target),sizeof(target));
        if(n!=static_cast<int>(packet.size()))throw std::runtime_error("mDNS: запрос не отправлен");sent.emplace(id,type);allowed.push_back(type);
    };
    for(const auto& type:query_types())send(type);
    MdnsDiscovery result;std::size_t total_records=0;std::map<std::string,std::vector<DnsSdRecord>> peers;std::array<std::uint8_t,65536> bytes{};const auto start=Clock::now(),deadline=start+std::chrono::seconds(4);bool extra=false;
    const auto meta=mdns_type("_services._dns-sd._udp.local");
    while(Clock::now()<deadline&&result.responses+result.rejected<512){
        check_owner();
        if(!extra&&Clock::now()>=start+std::chrono::milliseconds(1700)){
            extra=true;std::vector<DnsName> found;
            for(const auto& [ip,recs]:peers)for(const auto& record:recs)if(record.type==12&&mdns_key(record.name)==mdns_key(meta)){
                try{auto type=mdns_type(mdns_display(record.target));if(!seen_types.contains(mdns_key(type))&&found.size()<8)found.push_back(std::move(type));}catch(const std::invalid_argument&){}
            }
            for(const auto& type:found)send(type);
        }
        WSAPOLLFD poll{socket.s,POLLRDNORM,0};int ready=WSAPoll(&poll,1,100);if(ready==SOCKET_ERROR)throw std::runtime_error("mDNS: ошибка ожидания UDP");if(!ready)continue;if(!(poll.revents&POLLRDNORM))throw std::runtime_error("mDNS: UDP сокет закрыт");
        sockaddr_in from{};int from_len=sizeof(from);int n=recvfrom(socket.s,reinterpret_cast<char*>(bytes.data()),static_cast<int>(bytes.size()),0,reinterpret_cast<sockaddr*>(&from),&from_len);
        if(n==SOCKET_ERROR){if(WSAGetLastError()==WSAEWOULDBLOCK)continue;++result.rejected;continue;}
        auto ip=ip_text(from);
        if(n<12||from.sin_family!=AF_INET||ntohs(from.sin_port)!=port||(fixture?ip!="127.0.0.1":!lan_scope_contains(scope,ip))){++result.rejected;continue;}
        auto id=static_cast<std::uint16_t>((bytes[0]<<8)|bytes[1]);auto query=sent.find(id);if(query==sent.end()){++result.rejected;continue;}
        try{
            auto response=mdns_response(std::span<const std::uint8_t>(bytes.data(),static_cast<std::size_t>(n)),id,query->second);
            auto it=peers.find(ip);if(it==peers.end()){if(peers.size()>=128){++result.rejected;continue;}it=peers.emplace(ip,std::vector<DnsSdRecord>{}).first;}
            auto& dst=it->second;if(response.records.size()>1024-dst.size()||response.records.size()>8192-total_records){++result.rejected;continue;}
            total_records+=response.records.size();for(auto& record:response.records)dst.push_back(std::move(record));++result.responses;
        }catch(const std::invalid_argument&){++result.rejected;}
    }
    check_owner();if(!fixture&&!same_scope(scope))throw std::runtime_error("mDNS: сеть изменилась во время проверки");
    for(const auto& [ip,recs]:peers)for(auto service:mdns_services(recs,allowed)){
        std::erase_if(service.ipv4,[&](const std::string& value){return fixture?value!="127.0.0.1":!lan_scope_contains(scope,value);});
        if(result.services.size()>=512)break;result.services.push_back({ip,std::move(service)});
    }return result;
}
}
MdnsDiscovery discover_mdns(const LanScope& scope,std::stop_token stop,std::function<bool()> owner){return collect(scope,5353,false,stop,owner);}
MdnsDiscovery mdns_loopback_fixture(unsigned short port,std::stop_token stop,std::function<bool()> owner){if(port<1024||port==5353)throw std::invalid_argument("mDNS: неверный fixture порт");return collect({},port,true,stop,owner);}
}
