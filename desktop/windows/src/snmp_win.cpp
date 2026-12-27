#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include "contour/snmp.hpp"
#include "contour/lan_plan.hpp"
#include <array>
#include <algorithm>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace {struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock недоступен");}~Wsa(){WSACleanup();}};struct Sock{SOCKET h=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);~Sock(){if(h!=INVALID_SOCKET)closesocket(h);}};struct Stop{};}
SnmpScan snmp_read(std::string host,unsigned short port,std::string community,SnmpOid root,bool walk,std::stop_token stop){
    struct Wipe{std::string& v;~Wipe(){if(!v.empty())SecureZeroMemory(v.data(),v.size());}} wipe{community};
    SnmpScan out;try{
        auto ip=Subnet4::ip(host);if(!port||((ip>>24)!=127&&!private_lan_ipv4(ip)))throw std::invalid_argument("SNMP: только явно выбранный частный IPv4/localhost");
        if(stop.stop_requested())throw Stop{};Wsa wsa;Sock socket;if(socket.h==INVALID_SOCKET)throw std::runtime_error("SNMP UDP socket");
        u_long on=1;if(ioctlsocket(socket.h,FIONBIO,&on))throw std::runtime_error("SNMP nonblocking");
        sockaddr_in peer{};peer.sin_family=AF_INET;peer.sin_addr.s_addr=htonl(ip);peer.sin_port=htons(port);
        if(connect(socket.h,reinterpret_cast<const sockaddr*>(&peer),sizeof(peer))==SOCKET_ERROR)throw std::runtime_error("SNMP UDP endpoint");
        using Clock=std::chrono::steady_clock;auto overall=Clock::now()+std::chrono::seconds(30);auto current=root;
        for(unsigned step=0;step<(walk?200u:1u);++step){
            if(stop.stop_requested())throw Stop{};if(Clock::now()>=overall){out.note="Достигнут общий предел 30 секунд; обход неполный";return out;}
            std::uint32_t id=0;if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&id),sizeof(id),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("SNMP request ID");id&=0x7fffffffu;
            auto query=snmp_query(community,id,current,walk);struct WipeBytes{std::vector<std::uint8_t>& v;~WipeBytes(){if(!v.empty())SecureZeroMemory(v.data(),v.size());}} clear{query};
            auto n=send(socket.h,reinterpret_cast<const char*>(query.data()),static_cast<int>(query.size()),0);if(n!=static_cast<int>(query.size()))throw std::runtime_error("SNMP запрос не отправлен");
            std::array<std::uint8_t,65507> response{};struct ClearBuf{std::array<std::uint8_t,65507>& v;~ClearBuf(){SecureZeroMemory(v.data(),v.size());}} cb{response};
            auto until=std::min(overall,Clock::now()+std::chrono::seconds(4));int received=0;
            for(;;){if(stop.stop_requested())throw Stop{};if(Clock::now()>=until)throw std::runtime_error("SNMP: тайм-аут ответа");
                fd_set reads;FD_ZERO(&reads);FD_SET(socket.h,&reads);timeval wait{0,100000};auto ready=select(0,&reads,nullptr,nullptr,&wait);if(ready<0)throw std::runtime_error("SNMP select");if(!ready)continue;
                received=recv(socket.h,reinterpret_cast<char*>(response.data()),static_cast<int>(response.size()),0);if(received==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(received<=0)throw std::runtime_error("SNMP: ответ не получен");break;
            }
            auto value=snmp_response({response.data(),static_cast<std::size_t>(received)},community,id);
            if(value.end){out.complete=true;out.note="SNMP: "+value.type;if(!walk)out.rows.push_back(std::move(value));return out;}
            if(walk){
                if(value.oid<=current)throw std::runtime_error("SNMP GETNEXT: OID не увеличился");
                if(!snmp_in_branch(root,value.oid)){out.complete=true;out.note="Обход завершён на границе ветки";return out;}
                current=value.oid;
            }else if(value.oid!=current)throw std::runtime_error("SNMP: ответ не на запрошенный OID");
            out.rows.push_back(std::move(value));if(!walk){out.complete=true;out.note="Получено значение";return out;}
        }
        out.note="Достигнут лимит 200 значений; обход неполный";
    }catch(const Stop&){out.cancelled=true;out.note="Отменено";}
    catch(const std::exception& e){out.cancelled=stop.stop_requested();out.note=out.cancelled?"Отменено":e.what();}
    return out;
}
}
