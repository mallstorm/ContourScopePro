#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <atomic>
#include <mutex>
#include <set>
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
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
namespace {
using ScopedClock=std::chrono::steady_clock;
void wipe_snmp_text(std::string& value)noexcept{if(!value.empty())SecureZeroMemory(value.data(),value.size());value.clear();}
void wipe_snmp_value(SnmpValue& value)noexcept{
    wipe_snmp_text(value.value);wipe_snmp_text(value.type);
    if(!value.oid.empty())SecureZeroMemory(value.oid.data(),value.oid.size()*sizeof(std::uint32_t));value.oid.clear();
}
}
void clear_snmp_rows(SnmpScan& scan)noexcept{for(auto& row:scan.rows)wipe_snmp_value(row);scan.rows.clear();}
struct SnmpScopeLease::Impl{
    std::optional<LanScope> scope;std::string source,peer,scope_digest,route_digest;unsigned short port=0;unsigned index=0;
    std::function<bool()> owner;std::atomic_bool invalid=false;mutable std::mutex socket_mutex;SOCKET active=INVALID_SOCKET;bool used=false;
    std::optional<SnmpScopedReceipt> observed;ScopedClock::time_point last{};
    Impl(std::optional<LanScope> s,std::string local,std::string target,unsigned short p,unsigned i,std::string sd,std::string rd,std::function<bool()> valid):scope(std::move(s)),source(std::move(local)),peer(std::move(target)),scope_digest(std::move(sd)),route_digest(std::move(rd)),port(p),index(i),owner(std::move(valid)){}
    void revoke()noexcept{invalid.store(true);std::lock_guard lock(socket_mutex);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);}
    bool current(bool exact=false)noexcept{
        try{
            if(invalid.load()||!owner||!owner())throw Stop{};
            const auto now=ScopedClock::now();
            if(scope&&(exact||last==ScopedClock::time_point{}||now-last>=std::chrono::milliseconds(500))){
                last=now;const auto state=observe_network_scope();
                if(!state.owns_exact_scope(*scope)||std::count_if(state.scopes.begin(),state.scopes.end(),[&](const auto& current){return current.hardware&&lan_scope_receipt_key(current)==lan_scope_receipt_key(*scope);})!=1||!state.has_local_socket_source(source)||state.scope_digest(*scope)!=scope_digest||state.route_digest!=route_digest||!lan_guided_target(*scope,peer)||!lan_endpoint_onlink(*scope,peer))throw Stop{};
            }
            if(invalid.load()||!owner())throw Stop{};return true;
        }catch(...){revoke();return false;}
    }
    void require(bool exact=false){if(!current(exact))throw Stop{};}
    void locked_owner(){
        bool ok=false;try{ok=!invalid.load()&&owner&&owner();}catch(...){}
        if(!ok){invalid.store(true);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);throw Stop{};}
    }
    bool claim(){std::lock_guard lock(socket_mutex);if(invalid.load()||used)return false;used=true;return true;}
    void attach(SOCKET s){require(true);std::lock_guard lock(socket_mutex);locked_owner();if(!used||active!=INVALID_SOCKET||s==INVALID_SOCKET)throw Stop{};active=s;}
    void detach(SOCKET s)noexcept{std::lock_guard lock(socket_mutex);if(active==s)active=INVALID_SOCKET;}
    void bind_and_connect(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw Stop{};
        DWORD network_index=htonl(index),actual=0;int len=sizeof(actual);
        if(!index||setsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<const char*>(&network_index),sizeof(network_index))||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("SNMP: exact interface unavailable");
        sockaddr_in local{},remote{};local.sin_family=remote.sin_family=AF_INET;local.sin_addr.s_addr=htonl(Subnet4::ip(source));remote.sin_addr.s_addr=htonl(Subnet4::ip(peer));remote.sin_port=htons(port);
        if(bind(s,reinterpret_cast<const sockaddr*>(&local),sizeof(local))||::connect(s,reinterpret_cast<const sockaddr*>(&remote),sizeof(remote))==SOCKET_ERROR)throw std::runtime_error("SNMP: exact bind/connect unavailable");
    }
    void confirm_socket(SOCKET s,bool exact=true){
        require(exact);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw Stop{};
        sockaddr_in local{},remote{};int l=sizeof(local),r=sizeof(remote);DWORD actual=0;int len=sizeof(actual);
        if(getsockname(s,reinterpret_cast<sockaddr*>(&local),&l)||getpeername(s,reinterpret_cast<sockaddr*>(&remote),&r)||local.sin_family!=AF_INET||remote.sin_family!=AF_INET||l!=sizeof(local)||r!=sizeof(remote)||!local.sin_port||ntohs(remote.sin_port)!=port||Subnet4::text(ntohl(local.sin_addr.s_addr))!=source||Subnet4::text(ntohl(remote.sin_addr.s_addr))!=peer||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("SNMP: exact endpoint unavailable");
        auto receipt=SnmpScopedReceipt{source,peer,port,ntohs(local.sin_port),index};
        if(observed&&observed->source_port!=receipt.source_port)throw std::runtime_error("SNMP: local socket changed");observed=std::move(receipt);
    }
    template<class F>auto io(SOCKET s,F call){
        require();std::lock_guard lock(socket_mutex);locked_owner();if(active!=s||!observed)throw Stop{};return call();
    }
    // Final result linearizes against the same ownership gate, never after
    // observed revoke. UI must still discard a returned copy on later revoke.
    void finish(SOCKET s){confirm_socket(s);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s||!observed)throw Stop{};}
};
SnmpScopeLease::SnmpScopeLease(std::unique_ptr<Impl> p):impl_(std::move(p)){}
SnmpScopeLease::~SnmpScopeLease(){revoke();}
void SnmpScopeLease::revoke()noexcept{if(impl_)impl_->revoke();}
bool SnmpScopeLease::revoked()const noexcept{return !impl_||impl_->invalid.load();}
std::optional<SnmpScopedReceipt> SnmpScopeLease::receipt()const{if(!impl_)return {};std::lock_guard lock(impl_->socket_mutex);return impl_->observed;}
std::shared_ptr<SnmpScopeLease> SnmpScopeLease::for_lan(const LanScope& scope,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner){
    if(!port||port==5353||!owner||network_receipt_material(scope_digest,"snmp",1,1).empty()||network_receipt_material(route_digest,"snmp",1,1).empty()||!scope.interface_index||!lan_guided_target(scope,peer)||Subnet4::text(Subnet4::ip(peer))!=peer)throw std::invalid_argument("SNMP: точный локальный адрес или владелец не подтверждён");
    return std::shared_ptr<SnmpScopeLease>(new SnmpScopeLease(std::make_unique<Impl>(scope,scope.source,std::move(peer),port,scope.interface_index,std::move(scope_digest),std::move(route_digest),std::move(owner))));
}
std::shared_ptr<SnmpScopeLease> SnmpScopeLease::loopback_fixture(unsigned short port,std::function<bool()> owner){
    if(port<1024||port==5353||!owner)throw std::invalid_argument("SNMP: неверная fixture конечная точка");
    SOCKADDR_INET source{},target{},selected{};source.Ipv4.sin_family=target.Ipv4.sin_family=AF_INET;source.Ipv4.sin_addr.s_addr=target.Ipv4.sin_addr.s_addr=htonl(0x7f000001u);MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,0,&source,&target,0,&route,&selected)!=NO_ERROR||!route.InterfaceIndex||selected.si_family!=AF_INET||selected.Ipv4.sin_addr.s_addr!=source.Ipv4.sin_addr.s_addr)throw std::runtime_error("SNMP: loopback fixture маршрут отсутствует");
    MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=route.InterfaceIndex;if(GetIfEntry2(&adapter)!=NO_ERROR||adapter.Type!=IF_TYPE_SOFTWARE_LOOPBACK)throw std::runtime_error("SNMP: fixture не на loopback");
    return std::shared_ptr<SnmpScopeLease>(new SnmpScopeLease(std::make_unique<Impl>(std::nullopt,"127.0.0.1","127.0.0.1",port,route.InterfaceIndex,"","",std::move(owner))));
}
SnmpScan SnmpScopeLease::read(std::function<std::string()> provider,SnmpOid root,bool walk,std::stop_token stop){
    SnmpScan out;auto& p=*impl_;
    // Refuse duplicate callers without revoking the active owner's socket.
    if(!p.claim()){out.cancelled=p.invalid.load();out.note="Локальный запрос уже использован или отозван";return out;}
    std::stop_callback stop_callback(stop,[this]{revoke();});
    struct Word{std::string value;~Word(){wipe_snmp_text(value);}};
    const auto overall=ScopedClock::now()+std::chrono::seconds(30);
    try{
        p.require(true);if(!provider)throw std::invalid_argument("SNMP provider required");(void)snmp_oid_text(root);
        Wsa wsa;Sock socket;if(socket.h==INVALID_SOCKET)throw std::runtime_error("SNMP UDP socket");
        u_long on=1;if(ioctlsocket(socket.h,FIONBIO,&on))throw std::runtime_error("SNMP nonblocking");
        p.attach(socket.h);struct Detach{Impl& p;SOCKET s;~Detach(){p.detach(s);}} detach{p,socket.h};
        p.bind_and_connect(socket.h);p.confirm_socket(socket.h);
        // Provider is short in-process caller code; do not hold socket lock.
        // On revocation during callback, its return value is wiped and no UDP follows.
        p.require(true);if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");Word community{provider()};provider={};p.confirm_socket(socket.h);
        auto current=root;std::set<std::uint32_t> ids;
        for(unsigned step=0;step<(walk?64u:1u);++step){
            p.require();if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");
            std::uint32_t id=0;for(unsigned tries=0;tries<32;++tries){if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&id),sizeof(id),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("SNMP request ID");id&=0x7fffffffu;if(id&&ids.insert(id).second)break;id=0;}if(!id)throw std::runtime_error("SNMP unique request ID");
            auto query=snmp_query(community.value,id,current,walk);struct WipeBytes{std::vector<std::uint8_t>& v;~WipeBytes(){if(!v.empty())SecureZeroMemory(v.data(),v.size());}} clear{query};
            p.confirm_socket(socket.h,false);if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");
            const auto n=p.io(socket.h,[&]{return send(socket.h,reinterpret_cast<const char*>(query.data()),static_cast<int>(query.size()),0);});if(n!=static_cast<int>(query.size()))throw std::runtime_error("SNMP request");
            std::array<std::uint8_t,65507> response{};struct ClearBuf{std::array<std::uint8_t,65507>& v;~ClearBuf(){SecureZeroMemory(v.data(),v.size());}} cb{response};
            auto until=std::min(overall,ScopedClock::now()+std::chrono::seconds(4));int received=0;
            for(;;){
                p.require();if(ScopedClock::now()>=until)throw std::runtime_error("SNMP response timeout");
                fd_set reads;FD_ZERO(&reads);FD_SET(socket.h,&reads);timeval wait{0,100000};auto ready=select(0,&reads,nullptr,nullptr,&wait);p.require();if(ready<0)throw std::runtime_error("SNMP select");if(!ready)continue;
                // Winsock connected UDP discards datagrams from other peer
                // addresses/ports. recv (not recvfrom) is the connected API:
                // https://learn.microsoft.com/windows/win32/api/winsock2/nf-winsock2-connect
                received=p.io(socket.h,[&]{return recv(socket.h,reinterpret_cast<char*>(response.data()),static_cast<int>(response.size()),0);});
                if(received==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
                if(received<=0)throw std::runtime_error("SNMP response");break;
            }
            p.confirm_socket(socket.h,false);if(ScopedClock::now()>=until)throw std::runtime_error("SNMP response deadline");
            auto value=snmp_scoped_response({response.data(),static_cast<std::size_t>(received)},community.value,id,current,walk);
            struct WipeValue{SnmpValue& v;~WipeValue(){wipe_snmp_value(v);}} clear_value{value};p.require();
            if(!walk){out.rows.push_back(value);out.complete=true;out.note="Получен ответ на точный запрос";p.finish(socket.h);if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");return out;}
            if(value.end||!snmp_in_branch(root,value.oid)){out.complete=true;out.note="Обход завершён";p.finish(socket.h);if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");return out;}
            current=value.oid;out.rows.push_back(value);
        }
        // Cap is a truthful partial result, not completed.
        p.finish(socket.h);if(ScopedClock::now()>=overall)throw std::runtime_error("SNMP deadline");out.capped=true;out.note="Достигнут предел 64 значений; обход неполный";return out;
    }catch(const Stop&){out.cancelled=true;}
    catch(...){out.cancelled=stop.stop_requested()||p.invalid.load();}
    revoke();clear_snmp_rows(out);out.complete=out.capped=false;out.note=out.cancelled?"Чтение отменено":"Ответ SNMP не подтверждён";
    return out;
}
}
