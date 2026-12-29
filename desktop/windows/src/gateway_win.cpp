#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <aclapi.h>
#include <sddl.h>
#include "contour/gateway_win.hpp"
#include "contour/profile_scan_win.hpp"
#include <mutex>
#include "contour/dns_health.hpp"
#include "contour/subscription.hpp"
#include "contour/platform.hpp"
#include <cstring>
#include <string_view>
#include "native_integrity_win.hpp"
#include "native_os_win.hpp"
#include "contour_i2p_manifest.hpp"
#include <objbase.h>
#include <set>
#include <cwchar>
#include <chrono>
#include <atomic>
#include <thread>
#include <stdexcept>
#include <sstream>
#include <vector>
#include <array>
#include <algorithm>
namespace contour {
namespace {
struct Handle {HANDLE h=nullptr;~Handle(){close();}void close(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}HANDLE take(){auto x=h;h=nullptr;return x;}};
struct Socket {SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
struct Winsock {Winsock(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock initialization failed");}~Winsock(){WSACleanup();}};
std::string random_password(){std::array<unsigned char,24> b{};if(BCryptGenRandom(nullptr,b.data(),static_cast<ULONG>(b.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Random generator failed");std::string s;for(auto x:b){s+="0123456789abcdef"[x>>4];s+="0123456789abcdef"[x&15];}return s;}
unsigned short free_port(){Winsock w;Socket s;s.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.s==INVALID_SOCKET)throw std::runtime_error("Loopback socket failed");BOOL exclusive=TRUE;setsockopt(s.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive));sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(s.s,reinterpret_cast<sockaddr*>(&a),sizeof(a)))throw std::runtime_error("Loopback bind failed");int n=sizeof(a);if(getsockname(s.s,reinterpret_cast<sockaddr*>(&a),&n))throw std::runtime_error("Loopback port failed");return ntohs(a.sin_port);}
bool listener_owned(unsigned short port,DWORD pid){
    DWORD size=0;GetExtendedTcpTable(nullptr,&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!size||size>8*1024*1024)return false;
    std::vector<unsigned char> buffer(size);if(GetExtendedTcpTable(buffer.data(),&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return false;
    auto t=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(buffer.data());
    for(DWORD i=0;i<t->dwNumEntries;++i){const auto& r=t->table[i];if(r.dwOwningPid==pid&&ntohs(static_cast<unsigned short>(r.dwLocalPort))==port&&r.dwLocalAddr==htonl(INADDR_LOOPBACK))return true;}return false;
}


 using RelayClock=std::chrono::steady_clock;
    struct Flow{std::array<char,32768> data{};std::size_t begin=0,end=0;bool eof=false,shut=false;~Flow(){SecureZeroMemory(data.data(),data.size());}};
    template<class Alive> void relay_tcp(SOCKET a,SOCKET b,std::stop_token stop,Alive alive){
        Flow ab,ba;auto last=RelayClock::now();
        auto read=[&](SOCKET from,Flow& f){if(f.begin!=f.end||f.eof)return true;f.begin=f.end=0;auto n=recv(from,f.data.data(),static_cast<int>(f.data.size()),0);if(n==0){f.eof=true;return true;}if(n<0)return WSAGetLastError()==WSAEWOULDBLOCK;f.end=static_cast<std::size_t>(n);return true;};
        auto write=[&](SOCKET to,Flow& f){if(f.begin==f.end)return true;auto n=send(to,f.data.data()+f.begin,static_cast<int>(f.end-f.begin),0);if(n<0)return WSAGetLastError()==WSAEWOULDBLOCK;if(n==0)return false;f.begin+=static_cast<std::size_t>(n);return true;};
        while(!stop.stop_requested()&&alive()&&RelayClock::now()-last<std::chrono::minutes(10)){
            if(ab.eof&&ab.begin==ab.end&&!ab.shut){shutdown(b,SD_SEND);ab.shut=true;}
            if(ba.eof&&ba.begin==ba.end&&!ba.shut){shutdown(a,SD_SEND);ba.shut=true;}
            if(ab.shut&&ba.shut)return;
            fd_set rd,wr,err;FD_ZERO(&rd);FD_ZERO(&wr);FD_ZERO(&err);
            if(!ab.eof&&ab.begin==ab.end)FD_SET(a,&rd);if(!ba.eof&&ba.begin==ba.end)FD_SET(b,&rd);
            if(ab.begin!=ab.end)FD_SET(b,&wr);if(ba.begin!=ba.end)FD_SET(a,&wr);FD_SET(a,&err);FD_SET(b,&err);
            timeval tv{0,100000};auto n=select(0,&rd,&wr,&err,&tv);if(n<0||FD_ISSET(a,&err)||FD_ISSET(b,&err))return;if(!n)continue;last=RelayClock::now();
            if(FD_ISSET(a,&rd)&&!read(a,ab))return;if(FD_ISSET(b,&rd)&&!read(b,ba))return;
            if(FD_ISSET(b,&wr)&&!write(b,ab))return;if(FD_ISSET(a,&wr)&&!write(a,ba))return;
        }
    }

 // Stable TCP ingress; forwards opaque SOCKS5 bytes only to the owned child slot.
 // No SOCKS credentials, destinations or payload are interpreted or logged here.
 class RotationFront {
    using Clock=std::chrono::steady_clock;
    struct Worker{std::shared_ptr<std::atomic_bool> done;std::jthread thread;};
    Winsock wsa_;Socket listener_;std::vector<unsigned short> slots_;HANDLE child_;DWORD child_pid_;unsigned interval_;unsigned short port_=0;
    Clock::time_point epoch_;std::shared_ptr<std::atomic_bool> lease_=std::make_shared<std::atomic_bool>(false);std::shared_ptr<std::atomic_int> preference_;std::shared_ptr<std::atomic<std::uint64_t>> selection_tick_;std::jthread acceptor_;
    static bool nonblocking(SOCKET s){u_long yes=1;return ioctlsocket(s,FIONBIO,&yes)==0;}
    bool alive()const{return WaitForSingleObject(child_,0)==WAIT_TIMEOUT;}
    bool connect_slot(Socket& socket,unsigned short port,std::stop_token stop){
        if(!alive()||!listener_owned(port,child_pid_))return false;
        socket.s=::socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(socket.s==INVALID_SOCKET||!nonblocking(socket.s))return false;
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(port);
        if(connect(socket.s,reinterpret_cast<const sockaddr*>(&address),sizeof(address))!=0){
            if(WSAGetLastError()!=WSAEWOULDBLOCK)return false;auto deadline=Clock::now()+std::chrono::seconds(2);bool connected=false;
            while(!stop.stop_requested()&&alive()&&Clock::now()<deadline){
                fd_set wr,err;FD_ZERO(&wr);FD_ZERO(&err);FD_SET(socket.s,&wr);FD_SET(socket.s,&err);timeval tv{0,100000};auto n=select(0,nullptr,&wr,&err,&tv);
                if(n<0||FD_ISSET(socket.s,&err))return false;if(!n)continue;
                int e=0,len=sizeof(e);if(getsockopt(socket.s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&e),&len)||e)return false;connected=true;break;
            }
            if(!connected)return false;
        }
        return alive()&&listener_owned(port,child_pid_)&&!stop.stop_requested();
    }
    void relay(SOCKET a,SOCKET b,std::stop_token stop){relay_tcp(a,b,stop,[this]{return lease_->load()&&alive();});}
    void serve(SOCKET raw,unsigned short port,std::stop_token stop){Socket client;client.s=raw;Socket backend;if(nonblocking(raw)&&connect_slot(backend,port,stop))relay(raw,backend.s,stop);}
    void run(std::stop_token stop)noexcept{
        std::vector<Worker> workers;
        try{
            workers.reserve(32);while(!stop.stop_requested()&&alive()){
                std::erase_if(workers,[](const auto& w){return w.done->load();});
                fd_set rd;FD_ZERO(&rd);FD_SET(listener_.s,&rd);timeval tv{0,100000};auto n=select(0,&rd,nullptr,nullptr,&tv);if(n<0)break;if(!n)continue;
                auto raw=accept(listener_.s,nullptr,nullptr);if(raw==INVALID_SOCKET){if(WSAGetLastError()==WSAEWOULDBLOCK)continue;break;}
                if(workers.size()>=32){closesocket(raw);continue;}
                Socket accepted;accepted.s=raw;auto preferred=slot();if(!preferred)continue;auto done=std::make_shared<std::atomic_bool>(false);auto port=slots_[*preferred];
                std::jthread thread([this,raw,port,done](std::stop_token st){try{serve(raw,port,st);}catch(...){}done->store(true);});accepted.s=INVALID_SOCKET;
                workers.push_back({done,std::move(thread)});
            }
        }catch(...){}
        lease_->store(false);for(auto& w:workers)w.thread.request_stop();
    }
public:
    RotationFront(std::vector<unsigned short> slots,HANDLE child,DWORD pid,unsigned interval,std::shared_ptr<std::atomic_int> preference={},std::shared_ptr<std::atomic<std::uint64_t>> selection_tick={}):slots_(std::move(slots)),child_(child),child_pid_(pid),interval_(interval),preference_(std::move(preference)),selection_tick_(std::move(selection_tick)){
        if(slots_.size()<2||slots_.size()>17||(!interval_&&!preference_)||!alive())throw std::runtime_error("Invalid rotation session");
        listener_.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener_.s==INVALID_SOCKET)throw std::runtime_error("Rotation socket failed");
        BOOL exclusive=TRUE;if(setsockopt(listener_.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)))throw std::runtime_error("Rotation exclusive socket failed");
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);int size=sizeof(a);
        if(bind(listener_.s,reinterpret_cast<sockaddr*>(&a),sizeof(a))||listen(listener_.s,32)||getsockname(listener_.s,reinterpret_cast<sockaddr*>(&a),&size)||!nonblocking(listener_.s))throw std::runtime_error("Rotation loopback listener failed");
        port_=ntohs(a.sin_port);epoch_=Clock::now();lease_->store(true);
        acceptor_=std::jthread([this](std::stop_token stop){run(stop);});
    }
    ~RotationFront(){lease_->store(false);if(acceptor_.joinable()){acceptor_.request_stop();acceptor_.join();}}
    bool healthy()const{return lease_->load()&&alive()&&listener_owned(port_,GetCurrentProcessId());}
    unsigned short port()const{return port_;}
    auto lease()const{return lease_;}
    std::optional<std::size_t> slot()const noexcept{if(preference_){const auto tick=selection_tick_?selection_tick_->load():0;const auto now=GetTickCount64();if(!tick||now<tick||now-tick>180000)return {};auto i=preference_->load();if(i<0||static_cast<std::size_t>(i)>=slots_.size())return {};return static_cast<std::size_t>(i);}return static_cast<std::size_t>((std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-epoch_).count()/interval_)%slots_.size());}
 };

struct Attributes {
    LPPROC_THREAD_ATTRIBUTE_LIST p=nullptr;bool ready=false;
    Attributes(){SIZE_T n=0;InitializeProcThreadAttributeList(nullptr,1,0,&n);p=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(),0,n));if(!p)throw std::runtime_error("Process attribute memory");if(!InitializeProcThreadAttributeList(p,1,0,&n)){HeapFree(GetProcessHeap(),0,p);p=nullptr;throw std::runtime_error("Process attribute initialization");}ready=true;}
    ~Attributes(){if(p){if(ready)DeleteProcThreadAttributeList(p);HeapFree(GetProcessHeap(),0,p);}}
};
}
GatewayProbeBinding::GatewayProbeBinding(unsigned short port,std::uint32_t pid,std::string user,std::string password,std::shared_ptr<void> process,std::shared_ptr<std::atomic_bool> lease,bool requires_authentication):port_(port),pid_(pid),user_(std::move(user)),password_(std::move(password)),process_(std::move(process)),lease_(std::move(lease)),requires_auth_(requires_authentication){}
GatewayProbeBinding::GatewayProbeBinding(GatewayProbeBinding&& other)noexcept:port_(std::exchange(other.port_,0)),pid_(std::exchange(other.pid_,0)),user_(std::move(other.user_)),password_(std::move(other.password_)),process_(std::move(other.process_)),lease_(std::move(other.lease_)),requires_auth_(other.requires_auth_){if(!other.password_.empty())SecureZeroMemory(other.password_.data(),other.password_.size());other.password_.clear();}
GatewayProbeBinding& GatewayProbeBinding::operator=(GatewayProbeBinding&& other)noexcept{
    if(this!=&other){if(!password_.empty())SecureZeroMemory(password_.data(),password_.size());port_=std::exchange(other.port_,0);pid_=std::exchange(other.pid_,0);user_=std::move(other.user_);password_=std::move(other.password_);process_=std::move(other.process_);lease_=std::move(other.lease_);requires_auth_=other.requires_auth_;if(!other.password_.empty())SecureZeroMemory(other.password_.data(),other.password_.size());other.password_.clear();}return *this;
}
GatewayProbeBinding::~GatewayProbeBinding(){if(!password_.empty())SecureZeroMemory(password_.data(),password_.size());}
bool GatewayProbeBinding::valid()const noexcept{try{return (requires_auth_?(!user_.empty()&&!password_.empty()):(user_.empty()&&password_.empty()))&&(!lease_||lease_->load())&&port_&&pid_&&process_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT&&GetProcessId(process_.get())==pid_&&listener_owned(port_,pid_);}catch(...){return false;}}

namespace {
class SmartDnsFront {
    using Clock=std::chrono::steady_clock;
    struct Worker{std::shared_ptr<std::atomic_bool> done;std::jthread thread;};
    Winsock wsa_;Socket listener_;Url endpoint_;std::optional<SecureDnsEndpoint> secure_;unsigned short secure_fixture_port_=0;bool fixture_=false;std::optional<GatewayProfile> upstream_;
    unsigned short port_=0;std::string password_;
    std::shared_ptr<std::atomic_bool> lease_=std::make_shared<std::atomic_bool>(false);
    std::atomic_bool done_{false};std::jthread acceptor_;
    static bool nonblocking(SOCKET s){u_long yes=1;return ioctlsocket(s,FIONBIO,&yes)==0;}
    bool active(std::stop_token stop)const{return lease_->load()&&!stop.stop_requested();}
    bool wait_io(SOCKET s,bool writing,Clock::time_point deadline,std::stop_token stop)const{
        while(active(stop)&&Clock::now()<deadline){
            fd_set rd,wr,err;FD_ZERO(&rd);FD_ZERO(&wr);FD_ZERO(&err);FD_SET(s,&err);
            if(writing)FD_SET(s,&wr);else FD_SET(s,&rd);
            timeval tv{0,100000};auto n=select(0,&rd,&wr,&err,&tv);
            if(n<0||FD_ISSET(s,&err))return false;if(n>0)return true;
        }return false;
    }
    bool read_exact(SOCKET s,unsigned char* p,std::size_t n,Clock::time_point deadline,std::stop_token stop)const{
        while(n&&wait_io(s,false,deadline,stop)){
            auto got=recv(s,reinterpret_cast<char*>(p),static_cast<int>(n),0);
            if(got<0&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
            if(got<=0)return false;p+=got;n-=static_cast<std::size_t>(got);
        }return n==0;
    }
    bool write_exact(SOCKET s,const unsigned char* p,std::size_t n,Clock::time_point deadline,std::stop_token stop)const{
        while(n&&wait_io(s,true,deadline,stop)){
            auto sent=send(s,reinterpret_cast<const char*>(p),static_cast<int>(n),0);
            if(sent<0&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
            if(sent<=0)return false;p+=sent;n-=static_cast<std::size_t>(sent);
        }return n==0;
    }
    bool reply(SOCKET s,unsigned char status,std::stop_token stop)const{
        const unsigned char bytes[]={5,status,0,1,0,0,0,0,0,0};
        return write_exact(s,bytes,sizeof(bytes),Clock::now()+std::chrono::seconds(3),stop);
    }
    bool authenticate(SOCKET s,Clock::time_point deadline,std::stop_token stop)const{
        struct Secret {std::array<unsigned char,255> u{},p{};~Secret(){SecureZeroMemory(u.data(),u.size());SecureZeroMemory(p.data(),p.size());}} secret;
        unsigned char head[2]{};
        if(!read_exact(s,head,2,deadline,stop)||head[0]!=5||!head[1])return false;
        if(!read_exact(s,secret.u.data(),head[1],deadline,stop))return false;
        const bool offered=std::find(secret.u.begin(),secret.u.begin()+head[1],2)!=secret.u.begin()+head[1];
        const unsigned char selected[]={5,static_cast<unsigned char>(offered?2:255)};
        if(!write_exact(s,selected,2,deadline,stop)||!offered)return false;
        if(!read_exact(s,head,2,deadline,stop)||head[0]!=1||!head[1])return false;
        const auto ulen=head[1];unsigned char plen=0;
        if(!read_exact(s,secret.u.data(),ulen,deadline,stop)||!read_exact(s,&plen,1,deadline,stop)||!plen||!read_exact(s,secret.p.data(),plen,deadline,stop))return false;
        constexpr std::string_view username="contour";
        unsigned mismatch=static_cast<unsigned>(ulen!=username.size())|static_cast<unsigned>(plen!=password_.size());
        for(std::size_t n=0;n<username.size();++n)mismatch|=secret.u[n]^static_cast<unsigned char>(username[n]);
        for(std::size_t n=0;n<password_.size();++n)mismatch|=secret.p[n]^static_cast<unsigned char>(password_[n]);
        const unsigned char auth[]={1,static_cast<unsigned char>(mismatch?1:0)};
        return write_exact(s,auth,2,deadline,stop)&&!mismatch;
    }
    bool connect_to(Socket& out,const std::string& ip,unsigned short port,std::stop_token stop)const{
        if(!active(stop))return false;
        sockaddr_storage storage{};int size=0;const auto text=wide(ip);
        if(ip.find(':')==std::string::npos){
            auto* a=reinterpret_cast<sockaddr_in*>(&storage);a->sin_family=AF_INET;a->sin_port=htons(port);
            if(InetPtonW(AF_INET,text.c_str(),&a->sin_addr)!=1)return false;size=sizeof(*a);
        }else{
            auto* a=reinterpret_cast<sockaddr_in6*>(&storage);a->sin6_family=AF_INET6;a->sin6_port=htons(port);
            if(InetPtonW(AF_INET6,text.c_str(),&a->sin6_addr)!=1)return false;size=sizeof(*a);
        }
        Socket candidate;candidate.s=WSASocketW(storage.ss_family,SOCK_STREAM,IPPROTO_TCP,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);if(candidate.s==INVALID_SOCKET||!nonblocking(candidate.s))return false;
        if(connect(candidate.s,reinterpret_cast<const sockaddr*>(&storage),size)){
            if(WSAGetLastError()!=WSAEWOULDBLOCK||!wait_io(candidate.s,true,Clock::now()+std::chrono::seconds(3),stop))return false;
            int err=0,n=sizeof(err);if(getsockopt(candidate.s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&err),&n)||err)return false;
        }
        if(!active(stop))return false;out.s=candidate.s;candidate.s=INVALID_SOCKET;return true;
    }
    bool resolve_connect(Socket& backend,const std::string& domain,unsigned short port,std::stop_token stop)const{
        // Bootstrap only the selected resolver hostname, never the requested target.
        auto selected=secure_;if(selected&&!fixture_){
            std::vector<std::string> peers;
            if(public_source_ipv4(selected->host)||public_source_ipv6(selected->host))peers.push_back(selected->host);else peers=resolve_source_host(selected->host,stop);
            if(!active(stop))return false;if(selected->strict_public_bootstrap||selected->transport==SecureDnsTransport::doh){try{selected->pinned_peer=choose_public_source_address(peers);}catch(...){return false;}}else{auto it=std::find_if(peers.begin(),peers.end(),[](const auto& ip){return public_source_ipv4(ip)||public_source_ipv6(ip);});if(it==peers.end())return false;selected->pinned_peer=*it;}
        }
        // Use only validated A/AAAA returned by the selected transport; never local target DNS or fallback provider.
        for(std::uint16_t type:{std::uint16_t(1),std::uint16_t(28)}){
            if(!active(stop))return false;
            DnsHealth dns;if(selected&&fixture_&&(selected->strict_public_bootstrap||selected->transport==SecureDnsTransport::doh)){auto owned=*selected;owned.pinned_peer="127.0.0.1";dns=probe_custom_dns_fixture(owned,domain,type,stop);}else dns=selected?probe_secure_dns(*selected,domain,type,stop):probe_doh(endpoint_,domain,type,stop);
            if(dns.state!=DnsHealthState::answered)continue;
            unsigned tries=0;
            for(const auto& ip:dns.values){
                const bool allowed=fixture_?((type==1&&ip=="127.0.0.1")||(secure_&&type==28&&ip=="::1")):(type==1?public_source_ipv4(ip):public_source_ipv6(ip));
                if(!allowed)continue;
                if(tries++==2)break;
                if(connect_to(backend,ip,port,stop))return true;
            }
        }return false;
    }
    // Request is the already validated SOCKS5 CONNECT frame. Downstream
    // credentials must never be copied into an upstream authentication header.
    struct Destination {std::string host;unsigned short port=0;unsigned char type=0;};
    Destination destination(const std::vector<unsigned char>& request) const{
        Destination out;out.type=request[3];out.port=static_cast<unsigned short>((request[request.size()-2]<<8)|request.back());
        if(out.type==3)out.host.assign(reinterpret_cast<const char*>(request.data()+5),request[4]);
        else if(out.type==1||out.type==4){
            wchar_t address[INET6_ADDRSTRLEN]{};
            if(InetNtopW(out.type==1?AF_INET:AF_INET6,const_cast<unsigned char*>(request.data()+4),address,INET6_ADDRSTRLEN))out.host=utf8(address);
        }return out;
    }
    static std::string auth_base64(std::string_view input){
        constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string result;result.reserve(((input.size()+2)/3)*4);
        for(std::size_t n=0;n<input.size();n+=3){
            unsigned a=static_cast<unsigned char>(input[n]),b=n+1<input.size()?static_cast<unsigned char>(input[n+1]):0,c=n+2<input.size()?static_cast<unsigned char>(input[n+2]):0;
            const auto v=(a<<16)|(b<<8)|c;result+=alphabet[(v>>18)&63];result+=alphabet[(v>>12)&63];result+=n+1<input.size()?alphabet[(v>>6)&63]:'=';result+=n+2<input.size()?alphabet[v&63]:'=';
        }return result;
    }
    bool http_connect(SOCKET backend,const GatewayProfile& p,const Destination& d,Clock::time_point deadline,std::stop_token stop)const{
        if(d.host.empty()||!d.port)return false;
        const auto authority=(d.type==4?"["+d.host+"]":d.host)+":"+std::to_string(d.port);
        struct Secret{std::string value;~Secret(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} request,auth,encoded;
        request.value.reserve(2048);request.value="CONNECT "+authority+" HTTP/1.1\r\nHost: "+authority+"\r\n";
        if(!p.user.empty()){
            auth.value.reserve(p.user.size()+p.password.size()+1);auth.value=p.user;auth.value+=':';auth.value+=p.password;
            encoded.value=auth_base64(auth.value);
            request.value+="Proxy-Authorization: Basic ";request.value+=encoded.value;request.value+="\r\n";
        }
        request.value+="\r\n";
        if(!write_exact(backend,reinterpret_cast<const unsigned char*>(request.value.data()),request.value.size(),deadline,stop))return false;
        // Byte-exact header read avoids eating any bytes from the established stream.
        std::string header;header.reserve(8192);unsigned char next=0;
        while(header.size()<8192){
            if(!read_exact(backend,&next,1,deadline,stop))return false;
            header.push_back(static_cast<char>(next));
            if(header.ends_with("\r\n\r\n"))break;
        }
        if(!header.ends_with("\r\n\r\n"))return false;
        auto end=header.find("\r\n");auto line=header.substr(0,end);
        return (line.starts_with("HTTP/1.1 200")||line.starts_with("HTTP/1.0 200"))&&(line.size()==12||line[12]==' ')&&active(stop);
    }
    bool socks4_connect(SOCKET backend,const GatewayProfile& p,const Destination& d,Clock::time_point deadline,std::stop_token stop)const{
        if(d.host.empty()||!d.port||d.type==4)return false;
        std::array<unsigned char,4> ipv4{};bool named=p.protocol=="socks4a"&&d.type==3;
        if(named)ipv4={0,0,0,1};
        else {
            auto parse=[&](const std::string& ip){return InetPtonW(AF_INET,wide(ip).c_str(),ipv4.data())==1;};
            bool valid=parse(d.host);
            if(!valid&&d.type==3&&p.protocol=="socks4"){
                // SOCKS4 cannot carry a hostname; explicit mode performs target DNS
                // locally, but the only TCP connection remains the chosen upstream.
                for(const auto& ip:resolve_source_host(d.host,stop))if(parse(ip)){valid=true;break;}
            }
            if(!valid||(ipv4[0]==0&&ipv4[1]==0&&ipv4[2]==0))return false;
        }
        std::vector<unsigned char> request{4,1,static_cast<unsigned char>(d.port>>8),static_cast<unsigned char>(d.port&255)};
        request.insert(request.end(),ipv4.begin(),ipv4.end());request.insert(request.end(),p.user.begin(),p.user.end());request.push_back(0);
        if(named){request.insert(request.end(),d.host.begin(),d.host.end());request.push_back(0);}
        unsigned char response[8]{};
        return write_exact(backend,request.data(),request.size(),deadline,stop)&&read_exact(backend,response,sizeof(response),deadline,stop)&&response[0]==0&&response[1]==90&&active(stop);
    }
    bool upstream_connect(Socket& backend,const std::vector<unsigned char>& request,std::stop_token stop)const{
        if(!upstream_||!active(stop))return false;
        const auto& p=*upstream_;
        std::vector<std::string> addresses;IN_ADDR v4{};IN6_ADDR v6{};
        auto host=wide(p.host);
        if(InetPtonW(AF_INET,host.c_str(),&v4)==1||InetPtonW(AF_INET6,host.c_str(),&v6)==1)addresses.push_back(p.host);
        else addresses=resolve_source_host(p.host,stop);
        unsigned tries=0;
        for(const auto& ip:addresses){
            if(!active(stop)||tries++>=2)return false;
            if(p.port==port_&&(ip.starts_with("127.")||ip=="::1"))continue;
            if(connect_to(backend,ip,p.port,stop))break;
        }
        if(backend.s==INVALID_SOCKET)return false;
        const auto deadline=Clock::now()+std::chrono::seconds(6);
        if(p.protocol=="http")return http_connect(backend.s,p,destination(request),deadline,stop);
        if(p.protocol=="socks4"||p.protocol=="socks4a")return socks4_connect(backend.s,p,destination(request),deadline,stop);
        const unsigned char method=p.user.empty()?0:2;
        const unsigned char greeting[]={5,1,method};unsigned char response[4]{};
        if(!write_exact(backend.s,greeting,3,deadline,stop)||!read_exact(backend.s,response,2,deadline,stop)||response[0]!=5||response[1]!=method)return false;
        if(method==2){
            struct Auth{std::vector<unsigned char> bytes;~Auth(){if(!bytes.empty())SecureZeroMemory(bytes.data(),bytes.size());}} auth;
            auth.bytes.reserve(3+p.user.size()+p.password.size());auth.bytes.push_back(1);auth.bytes.push_back(static_cast<unsigned char>(p.user.size()));
            auth.bytes.insert(auth.bytes.end(),p.user.begin(),p.user.end());auth.bytes.push_back(static_cast<unsigned char>(p.password.size()));auth.bytes.insert(auth.bytes.end(),p.password.begin(),p.password.end());
            if(!write_exact(backend.s,auth.bytes.data(),auth.bytes.size(),deadline,stop)||!read_exact(backend.s,response,2,deadline,stop)||response[0]!=1||response[1]!=0)return false;
        }
        if(!write_exact(backend.s,request.data(),request.size(),deadline,stop)||!read_exact(backend.s,response,4,deadline,stop)||response[0]!=5||response[1]!=0||response[2]!=0)return false;
        std::array<unsigned char,257> tail{};std::size_t n=0;
        if(response[3]==1)n=6;else if(response[3]==4)n=18;else if(response[3]==3){unsigned char len=0;if(!read_exact(backend.s,&len,1,deadline,stop)||!len)return false;n=len+2;}else return false;
        return read_exact(backend.s,tail.data(),n,deadline,stop)&&active(stop);
    }
    void serve(SOCKET raw,std::stop_token stop){
        Socket client;client.s=raw;if(!nonblocking(raw))return;
        const auto deadline=Clock::now()+std::chrono::seconds(6);
        if(!authenticate(raw,deadline,stop))return;
        unsigned char h[4]{};
        if(!read_exact(raw,h,4,deadline,stop)||h[0]!=5||h[2]!=0)return;
        if(h[1]!=1){reply(raw,7,stop);return;}
        if(upstream_){
            std::vector<unsigned char> request(h,h+4);std::array<unsigned char,257> tail{};std::size_t n=0;
            if(h[3]==1)n=6;else if(h[3]==4)n=18;else if(h[3]==3){
                unsigned char len=0;if(!read_exact(raw,&len,1,deadline,stop)||!len)return;
                request.push_back(len);n=len+2;
            }else{reply(raw,8,stop);return;}
            if(!read_exact(raw,tail.data(),n,deadline,stop))return;
            if(tail[n-2]==0&&tail[n-1]==0){reply(raw,2,stop);return;}
            if(h[3]==3&&!public_source_hostname(std::string(reinterpret_cast<const char*>(tail.data()),n-2))){reply(raw,2,stop);return;}
            request.insert(request.end(),tail.begin(),tail.begin()+n);
            if(upstream_->protocol=="https"){
                auto target=destination(request);
                if(!relay_https_connect_proxy(*upstream_,target.host,target.port,static_cast<std::uintptr_t>(raw),
                    [&]{return reply(raw,0,stop);},[&]{return lease_->load();},stop))reply(raw,4,stop);
                return;
            }
            Socket backend;if(!upstream_connect(backend,request,stop)){reply(raw,4,stop);return;}
            if(reply(raw,0,stop))relay_tcp(raw,backend.s,stop,[this]{return lease_->load();});return;
        }
        if(h[3]!=3){
            // Consume a valid literal frame before reporting unsupported address type.
            std::array<unsigned char,18> literal{};const auto n=h[3]==1?6u:h[3]==4?18u:0u;
            if(n&&!read_exact(raw,literal.data(),n,deadline,stop))return;
            reply(raw,8,stop);return;
        } // caller must send the domain, not a system-resolved literal IP
        unsigned char len=0;std::array<unsigned char,255> name{};
        if(!read_exact(raw,&len,1,deadline,stop)||!len||!read_exact(raw,name.data(),len,deadline,stop)||!read_exact(raw,h,2,deadline,stop))return;
        const unsigned short port=static_cast<unsigned short>((h[0]<<8)|h[1]);
        auto host=std::string(reinterpret_cast<const char*>(name.data()),len);
        if(!port||!public_source_hostname(host)||(fixture_&&(host!="contour-ci.example.com"||port!=(secure_?secure_fixture_port_:endpoint_.port)))){reply(raw,2,stop);return;}
        Socket backend;
        if(!resolve_connect(backend,host,port,stop)){reply(raw,4,stop);return;}
        if(reply(raw,0,stop))relay_tcp(raw,backend.s,stop,[this]{return lease_->load();});
    }
    void run(std::stop_token stop)noexcept{
        {
            std::vector<Worker> workers;
            try{
                workers.reserve(8);
                while(active(stop)){
                    std::erase_if(workers,[](const Worker& w){return w.done->load();});
                    fd_set rd;FD_ZERO(&rd);FD_SET(listener_.s,&rd);timeval tv{0,200000};auto ready=select(0,&rd,nullptr,nullptr,&tv);
                    if(ready<0)break;if(!ready)continue;
                    Socket accepted;accepted.s=accept(listener_.s,nullptr,nullptr);
                    if(accepted.s==INVALID_SOCKET){if(WSAGetLastError()==WSAEWOULDBLOCK)continue;break;}
                    if(!SetHandleInformation(reinterpret_cast<HANDLE>(accepted.s),HANDLE_FLAG_INHERIT,0))continue;
                    if(workers.size()>=(secure_?4u:8u))continue;
                    auto done=std::make_shared<std::atomic_bool>(false);auto raw=accepted.s;
                    std::jthread t([this,raw,done](std::stop_token st){try{serve(raw,st);}catch(...){}done->store(true);});
                    accepted.s=INVALID_SOCKET;workers.push_back({done,std::move(t)});
                }
            }catch(...){}
            lease_->store(false);
            // Close the listener before waiting for any bounded in-flight DNS.
            if(listener_.s!=INVALID_SOCKET){closesocket(listener_.s);listener_.s=INVALID_SOCKET;}
            for(auto& w:workers)w.thread.request_stop();
        }
        done_.store(true);
    }
    void start_listener(){
        listener_.s=WSASocketW(AF_INET,SOCK_STREAM,IPPROTO_TCP,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);if(listener_.s==INVALID_SOCKET)throw std::runtime_error("Smart DNS: loopback socket");
        BOOL exclusive=TRUE;if(setsockopt(listener_.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)))throw std::runtime_error("Smart DNS: exclusive socket");
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);int size=sizeof(a);
        if(bind(listener_.s,reinterpret_cast<sockaddr*>(&a),sizeof(a))||listen(listener_.s,8)||getsockname(listener_.s,reinterpret_cast<sockaddr*>(&a),&size)||!nonblocking(listener_.s))throw std::runtime_error("Smart DNS: loopback bind/listen");
        port_=ntohs(a.sin_port);lease_->store(true);acceptor_=std::jthread([this](std::stop_token stop){run(stop);});
    }
public:
    SmartDnsFront(Url endpoint,bool fixture):endpoint_(std::move(endpoint)),fixture_(fixture),password_(random_password()){start_listener();}
    SmartDnsFront(SecureDnsEndpoint endpoint,unsigned short fixture_port):secure_(std::move(endpoint)),secure_fixture_port_(fixture_port),fixture_(fixture_port!=0),password_(random_password()){start_listener();}
    explicit SmartDnsFront(GatewayProfile profile):upstream_(std::move(profile)),password_(random_password()){start_listener();}
    ~SmartDnsFront(){request_stop();if(acceptor_.joinable())acceptor_.join();if(!password_.empty())SecureZeroMemory(password_.data(),password_.size());if(upstream_&&!upstream_->password.empty())SecureZeroMemory(upstream_->password.data(),upstream_->password.size());}
    void request_stop()noexcept{lease_->store(false);if(acceptor_.joinable())acceptor_.request_stop();}
    bool done()const noexcept{return done_.load();}
    bool healthy()const{return lease_->load()&&listener_owned(port_,GetCurrentProcessId());}
    unsigned short port()const noexcept{return port_;}
    const std::string& password()const noexcept{return password_;}
    auto lease()const{return lease_;}
};
}
struct NativeSmartDnsGateway::Impl {
    std::unique_ptr<SmartDnsFront> session;
    SmartDnsGatewayPhase phase=SmartDnsGatewayPhase::off;
    std::chrono::steady_clock::time_point deadline;
    std::string error;
};
NativeSmartDnsGateway::NativeSmartDnsGateway():p_(std::make_unique<Impl>()){}
NativeSmartDnsGateway::~NativeSmartDnsGateway(){stop();}
void NativeSmartDnsGateway::start(const Url& endpoint){start_impl(endpoint,false);}
void NativeSmartDnsGateway::start_fixture(const Url& endpoint){start_impl(endpoint,true);}
void NativeSmartDnsGateway::start_impl(const Url& endpoint,bool fixture){
    auto& p=*p_;if(p.session)throw std::runtime_error("Остановите текущий Smart DNS шлюз");
    p.error.clear();
    try{
        if(!endpoint.secure()||!endpoint.port||
           (fixture?endpoint.host!="127.0.0.1":!(public_source_hostname(endpoint.host)||public_source_ipv4(endpoint.host)||public_source_ipv6(endpoint.host))))throw std::invalid_argument("Smart DNS: допустим только HTTPS DoH");
        p.session=std::make_unique<SmartDnsFront>(endpoint,fixture);
        p.phase=SmartDnsGatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    }catch(const std::exception& e){p.phase=SmartDnsGatewayPhase::error;p.error=e.what();}
}
void NativeSmartDnsGateway::start(const SecureDnsEndpoint& endpoint){
    auto& p=*p_;if(p.session)throw std::runtime_error("Остановите текущий Smart DNS шлюз");p.error.clear();
    try{
        const auto address=(endpoint.host.find(':')!=std::string::npos?"["+endpoint.host+"]":endpoint.host)+":"+std::to_string(endpoint.port);
        auto checked=parse_secure_dns_endpoint(endpoint.transport==SecureDnsTransport::doh?canonical_custom_dns_endpoint(endpoint):address,endpoint.transport,true);
        if(checked.host!=endpoint.host||checked.port!=endpoint.port||checked.https_path!=endpoint.https_path||!endpoint.port||!endpoint.pinned_peer.empty())throw std::invalid_argument("Smart DNS: неверный адрес DoT/DoQ");
        if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty())throw std::runtime_error(compatibility);
        const auto actual=bundled_xray().parent_path().parent_path()/L"sing-box"/L"sing-box.exe";
        Handle checked_core;checked_core.h=CreateFileW(actual.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked_core.h==INVALID_HANDLE_VALUE||!verify_native_file(checked_core.h,"221a7ecb4e3caa723f77976ed4e085d625f54d776d1425492aeef4a90cb814d6"))throw std::runtime_error("sing-box 1.14.11 missing or SHA-256 mismatch");
        checked.strict_public_bootstrap=endpoint.strict_public_bootstrap||endpoint.transport==SecureDnsTransport::doh;
        p.session=std::make_unique<SmartDnsFront>(std::move(checked),0);
        p.phase=SmartDnsGatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    }catch(const std::exception& e){p.phase=SmartDnsGatewayPhase::error;p.error=e.what();}
}
void NativeSmartDnsGateway::start_secure_fixture(const SecureDnsEndpoint& endpoint,unsigned short target_port){
    auto& p=*p_;if(p.session||endpoint.host!="127.0.0.1"||!endpoint.port||!target_port||!endpoint.pinned_peer.empty())throw std::invalid_argument("Owned secure DNS fixture only");
    wchar_t hosted[32]{};if(GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted")throw std::invalid_argument("Owned hosted fixture only");
    p.session=std::make_unique<SmartDnsFront>(endpoint,target_port);p.error.clear();p.phase=SmartDnsGatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
}
void NativeSmartDnsGateway::request_stop()noexcept{
    auto& p=*p_;if(p.session){p.session->request_stop();p.phase=SmartDnsGatewayPhase::stopping;}else{p.phase=SmartDnsGatewayPhase::off;p.error.clear();}
}
void NativeSmartDnsGateway::stop()noexcept{request_stop();p_->session.reset();p_->phase=SmartDnsGatewayPhase::off;p_->error.clear();}
SmartDnsGatewayPhase NativeSmartDnsGateway::poll(){
    auto& p=*p_;if(!p.session)return p.phase;
    if(p.session->done()){
        p.session.reset();
        if(p.phase==SmartDnsGatewayPhase::stopping)p.phase=SmartDnsGatewayPhase::off;
        else if(p.phase!=SmartDnsGatewayPhase::error){p.phase=SmartDnsGatewayPhase::error;p.error="Smart DNS: слушатель остановлен";}
        return p.phase;
    }
    if(p.phase==SmartDnsGatewayPhase::stopping||p.phase==SmartDnsGatewayPhase::error)return p.phase;
    if(p.session->healthy())p.phase=SmartDnsGatewayPhase::listening;
    else if(p.phase==SmartDnsGatewayPhase::listening||std::chrono::steady_clock::now()>p.deadline){
        p.session->request_stop();p.phase=SmartDnsGatewayPhase::error;p.error="Smart DNS: слушатель не подтверждён";
    }
    return p.phase;
}
unsigned short NativeSmartDnsGateway::port()const{return p_->phase==SmartDnsGatewayPhase::listening&&p_->session&&p_->session->healthy()?p_->session->port():0;}
std::string NativeSmartDnsGateway::user()const{return port()?"contour":"";}
std::string NativeSmartDnsGateway::password()const{return port()?p_->session->password():"";}
std::string NativeSmartDnsGateway::error()const{return p_->error;}
std::optional<GatewayProbeBinding> NativeSmartDnsGateway::probe_binding()const{
    const auto local=port();if(!local)return {};
    HANDLE handle=nullptr;if(!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&handle,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0))return {};
    std::shared_ptr<void> process(handle,[](void* h){if(h)CloseHandle(h);});
    GatewayProbeBinding bound(local,GetCurrentProcessId(),user(),password(),std::move(process),p_->session->lease());
    if(!bound.valid())return {};return std::optional<GatewayProbeBinding>(std::move(bound));
}

struct NativeGateway::Impl {
    Handle process,job;DWORD pid=0;unsigned short port=0;std::string user,pass,error;
    std::unique_ptr<SmartDnsFront> native_socks;
    std::vector<SingBoxEndpoint> endpoints;bool socks_ingress=false,pool_fixture=false,dns_route_fixture=false;std::unique_ptr<NativeGateway> pool_bridge;std::vector<GatewayProfile> pending_pool;std::filesystem::path pending_pool_exe;unsigned rotation_seconds=0;std::vector<unsigned short> rotation_slots;std::unique_ptr<RotationFront> rotation_front;bool score_mode=false;std::vector<unsigned short> rating_ports;std::jthread rating_worker;
    struct RatingSession{std::mutex mutex;std::vector<ServerRating> stats;std::uint64_t now_ms=0;std::shared_ptr<std::atomic_int> preferred=std::make_shared<std::atomic_int>(-1);std::shared_ptr<std::atomic<std::uint64_t>> tick=std::make_shared<std::atomic<std::uint64_t>>(0);};std::shared_ptr<RatingSession> rating;
    GatewayPhase phase=GatewayPhase::off;std::chrono::steady_clock::time_point deadline;
    void stop() noexcept {if(rating_worker.joinable())rating_worker.request_stop();native_socks.reset();rotation_front.reset();if(rating_worker.joinable())rating_worker.join();rating.reset();rating_ports.clear();score_mode=false;rotation_slots.clear();rotation_seconds=0;if(job.h)TerminateJobObject(job.h,0);if(process.h)WaitForSingleObject(process.h,1000);process.close();job.close();pid=0;port=0;socks_ingress=false;pool_fixture=false;dns_route_fixture=false;pool_bridge.reset();pending_pool.clear();pending_pool_exe.clear();user.clear();if(!pass.empty())SecureZeroMemory(pass.data(),pass.size());pass.clear();for(auto& e:endpoints){if(!e.password.empty())SecureZeroMemory(e.password.data(),e.password.size());}endpoints.clear();phase=GatewayPhase::off;error.clear();}
    void fail(const std::string& message){stop();phase=GatewayPhase::error;error=message;}
};
NativeGateway::NativeGateway():p_(std::make_unique<Impl>()){}
NativeGateway::~NativeGateway(){stop();}
void NativeGateway::stop() noexcept {p_->stop();}
void NativeGateway::start(const std::filesystem::path& exe,const GatewayProfile& profile,GatewayIngress ingress){
    start_core(exe,{profile},ingress);
}
bool native_classic_relay_supported(const GatewayProfile& p) noexcept{return p.protocol=="socks5"||p.protocol=="socks4"||p.protocol=="socks4a"||p.protocol=="http"||p.protocol=="https";}
void NativeGateway::start_native_socks(const GatewayProfile& profile){
    stop();auto& p=*p_;
    try{
        const bool v4=profile.protocol=="socks4"||profile.protocol=="socks4a";
        if(!native_classic_relay_supported(profile)||!profile.port||profile.host.empty()||profile.user.size()>255||profile.password.size()>255||
           (v4?(!profile.password.empty()||profile.user.find('\0')!=std::string::npos):(profile.user.empty()!=profile.password.empty()))||
           ((profile.protocol=="http"||profile.protocol=="https")&&profile.user.find(':')!=std::string::npos))throw std::invalid_argument("Нативный режим: HTTP(S) CONNECT, SOCKS4/4a/5 с допустимыми данными доступа");
        // Validated profile from the user's saved or explicitly entered server. No core, no OS route.
        p.native_socks=std::make_unique<SmartDnsFront>(profile);p.socks_ingress=true;p.port=p.native_socks->port();p.user="contour";p.pass=p.native_socks->password();
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    }catch(const std::exception& e){p.fail(e.what());}
}
bool NativeGateway::native_socks_active()const noexcept{return bool(p_->native_socks);}
void NativeGateway::start_singbox(const std::filesystem::path& exe,const std::vector<GatewayProfile>& profiles){
    if(profiles.empty()||profiles.size()>32||std::any_of(profiles.begin(),profiles.end(),[](const auto& profile){return !profile.requires_singbox();})){p_->fail("Invalid native bridge profiles");return;}
    start_core(exe,profiles,GatewayIngress::socks5);
}
void NativeGateway::start_pool(const std::filesystem::path& exe,std::vector<GatewayProfile> profiles,unsigned rotation_seconds,bool score_mode){start_pool_common(exe,std::move(profiles),false,rotation_seconds,score_mode);}
void NativeGateway::start_pool_fixture(const std::filesystem::path& exe,std::vector<GatewayProfile> profiles,unsigned rotation_seconds,bool score_mode){
    wchar_t ci[8]{},environment[32]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",environment,32)!=13||std::wstring(environment)!=L"github-hosted"){p_->fail("Pool fixture requires disposable hosted CI");return;}
    if(std::any_of(profiles.begin(),profiles.end(),[](const auto& profile){return profile.host!="127.0.0.1"||(profile.protocol!="socks5"&&profile.protocol!="socks4a");})){p_->fail("Pool fixture accepts only owned loopback SOCKS profiles");return;}
    start_pool_common(exe,std::move(profiles),true,rotation_seconds,score_mode);
}
void NativeGateway::start_pool_common(const std::filesystem::path& exe,std::vector<GatewayProfile> profiles,bool fixture,unsigned rotation_seconds,bool score_mode){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute()||profiles.size()<2||profiles.size()>17)throw std::runtime_error("Pool requires primary and 1–16 distinct reserves");
        if(rotation_seconds&&(rotation_seconds<(fixture?3u:60u)||rotation_seconds>21600))throw std::runtime_error("Rotation interval outside allowed range");p.rotation_seconds=rotation_seconds;if(rotation_seconds&&score_mode)throw std::runtime_error("Score and timer modes are exclusive");p.score_mode=score_mode;
        std::set<std::string> seen;std::vector<GatewayProfile> alternate;
        for(const auto& profile:profiles){
            if(profile.protocol=="direct")throw std::runtime_error("Direct exit is not allowed in an automatic pool");
            auto canonical=profile.requires_singbox()?profile.singbox_outbound("compare"):profile.outbound();
            if(!seen.insert(canonical.dump()).second)throw std::runtime_error("Duplicate pool profile");
            if(profile.requires_singbox())alternate.push_back(profile);
        }
        p.socks_ingress=true;p.pool_fixture=fixture;
        if(!alternate.empty()){
            p.pool_bridge=std::make_unique<NativeGateway>();p.pool_bridge->start_singbox(exe,alternate);
            if(p.pool_bridge->poll()==GatewayPhase::error)throw std::runtime_error(p.pool_bridge->error());
            p.pending_pool=std::move(profiles);p.pending_pool_exe=exe;p.phase=GatewayPhase::starting;return;
        }
        start_pool_bound(exe,profiles);
    }catch(const std::exception& e){p.fail(e.what());}
}
void NativeGateway::start_pool_bound(const std::filesystem::path& exe,const std::vector<GatewayProfile>& profiles){
    auto& p=*p_;p.user="contour";p.pass=random_password();Json config;
    if(p.rotation_seconds||p.score_mode){std::set<unsigned short> used;auto unique_port=[&]{auto port=free_port();while(!used.insert(port).second)port=free_port();return port;};for(std::size_t n=0;n<profiles.size();++n)p.rotation_slots.push_back(unique_port());p.port=p.rotation_slots.front();if(p.score_mode){for(std::size_t n=0;n<profiles.size();++n)p.rating_ports.push_back(unique_port());config=gateway_score_config(profiles,p.rotation_slots,p.rating_ports,p.user,p.pass);}else config=gateway_rotation_config(profiles,p.rotation_slots,p.user,p.pass);}else{p.port=free_port();config=gateway_pool_config(profiles,p.port,p.user,p.pass);}
    if(p.pool_fixture){config["observatory"]["probeURL"]="http://probe.contour.invalid/health";config["observatory"]["probeInterval"]="1s";}
    launch_core(exe,false,config.dump());
}
void NativeGateway::start_core(const std::filesystem::path& exe,const std::vector<GatewayProfile>& profiles,GatewayIngress ingress){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute()||profiles.empty())throw std::runtime_error("Bundled core path invalid");p.socks_ingress=ingress==GatewayIngress::socks5;
        const bool alternate=profiles.front().requires_singbox();
        const auto actual=alternate?exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe":exe;
        std::string config;
        if(alternate){std::set<unsigned short> used;for(const auto& profile:profiles){auto port=free_port();while(!used.insert(port).second)port=free_port();p.endpoints.push_back({profile,port,"contour",random_password(),ingress});}
            p.port=p.endpoints.front().port;p.user=p.endpoints.front().user;p.pass=p.endpoints.front().password;config=singbox_config(p.endpoints).dump();
        }else{if(profiles.size()!=1)throw std::runtime_error("Xray gateway requires one profile");p.port=free_port();p.user="contour";p.pass=random_password();config=gateway_config(profiles.front(),p.port,p.user,p.pass,ingress).dump();}
        launch_core(actual,alternate,std::move(config));
    }catch(const std::exception& e){p.fail(e.what());}
}
void NativeGateway::start_dns_probe(const std::filesystem::path& exe,const SecureDnsEndpoint& endpoint,const std::string& domain){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute())throw std::runtime_error("Bundled core path invalid");
        if((endpoint.strict_public_bootstrap||endpoint.transport==SecureDnsTransport::doh)&&!(public_source_ipv4(endpoint.pinned_peer)||public_source_ipv6(endpoint.pinned_peer)))throw std::invalid_argument("Свой DNS: необходим подтверждённый публичный IP");
        p.port=free_port();auto config=secure_dns_probe_config(endpoint,domain,p.port).dump();
        const auto actual=exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe";
        launch_core(actual,true,std::move(config));
    }catch(const std::exception& e){p.fail(e.what());}
}
void NativeGateway::start_dns_route(const std::filesystem::path& exe,const SecureDnsEndpoint& endpoint,const std::vector<std::string>& domains,bool fixture){
    stop();auto& p=*p_;try{
        if(!exe.is_absolute())throw std::runtime_error("Bundled core path invalid");
        if(fixture){wchar_t hosted[32]{},ci[8]{};if(GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted"||GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true")throw std::runtime_error("Owned DNS bridge fixture requires hosted CI");}
        p.port=free_port();auto cfg=secure_dns_route_config(endpoint,domains,p.port,fixture);
        launch_core(exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe",true,cfg.dump());p.dns_route_fixture=fixture;
    }catch(const std::exception& e){p.fail(e.what());}
}
std::shared_ptr<void> NativeGateway::owned_dns_process()const{
    const auto& p=*p_;if(p.phase!=GatewayPhase::listening||p.socks_ingress||!p.process.h||!listener_owned(p.port,p.pid))return {};
    HANDLE h=nullptr;if(!DuplicateHandle(GetCurrentProcess(),p.process.h,GetCurrentProcess(),&h,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0))return {};
    return std::shared_ptr<void>(h,[](void* v){if(v)CloseHandle(v);});
}
std::uint32_t NativeGateway::terminate_owned_dns_fixture(){
    auto& p=*p_;wchar_t hosted[32]{},ci[8]{};if(GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted"||GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||!p.dns_route_fixture||p.phase!=GatewayPhase::listening||!p.process.h||!listener_owned(p.port,p.pid)||GetProcessId(p.process.h)!=p.pid)throw std::runtime_error("Only exact owned disposable DNS bridge may be terminated");
    FILETIME created{},ended{},kernel{},user{};if(!GetProcessTimes(p.process.h,&created,&ended,&kernel,&user)||WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT)throw std::runtime_error("Owned DNS process lifetime mismatch");
    const auto pid=p.pid;if(!TerminateProcess(p.process.h,71)||WaitForSingleObject(p.process.h,5000)!=WAIT_OBJECT_0)throw std::runtime_error("Owned DNS bridge fixture termination failed");return pid;
}
void NativeGateway::launch_core(const std::filesystem::path& actual,bool alternate,std::string config){
    auto& p=*p_;
    struct Wipe {std::string& value;~Wipe(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} wipe{config};
        if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty())throw std::runtime_error(compatibility);
        Handle checked;checked.h=CreateFileW(actual.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked.h==INVALID_HANDLE_VALUE||!(alternate?verify_native_file(checked.h,"221a7ecb4e3caa723f77976ed4e085d625f54d776d1425492aeef4a90cb814d6"):verify_native_file(checked.h)))throw std::runtime_error(alternate?"sing-box 1.14.11 missing or SHA-256 mismatch":"Xray 26.12.22 missing or SHA-256 mismatch");
        if(config.size()>49152){SecureZeroMemory(config.data(),config.size());throw std::runtime_error("Proxy config exceeds limit");}
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};Handle input,writer,nul;
        if(!CreatePipe(&input.h,&writer.h,&security,65536)||!SetHandleInformation(writer.h,HANDLE_FLAG_INHERIT,0))throw std::runtime_error("Config pipe failed");
        nul.h=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);if(nul.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Core output handle failed");
        p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("Job Object failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("Job configuration failed");
        Attributes attributes;HANDLE allowed[]={input.h,nul.h};
        if(!UpdateProcThreadAttribute(attributes.p,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowed,sizeof(allowed),nullptr,nullptr))throw std::runtime_error("Child handle list failed");
        STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;start.StartupInfo.hStdInput=input.h;start.StartupInfo.hStdOutput=nul.h;start.StartupInfo.hStdError=nul.h;start.lpAttributeList=attributes.p;
        PROCESS_INFORMATION proc{};std::wstring command=L"\""+actual.wstring()+L"\""+(alternate?L" run -c stdin":L" run -config stdin:");
        if(!CreateProcessW(actual.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,actual.parent_path().c_str(),&start.StartupInfo,&proc))throw std::runtime_error("Network core process launch failed (Windows "+std::to_string(GetLastError())+")");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("Cannot supervise network core process");}
        input.close();if(ResumeThread(thread.h)==static_cast<DWORD>(-1)){SecureZeroMemory(config.data(),config.size());throw std::runtime_error("Core resume failed");}
        DWORD written=0;BOOL sent=FALSE;std::atomic_bool delivered{false};
        std::thread transfer([&]{sent=WriteFile(writer.h,config.data(),static_cast<DWORD>(config.size()),&written,nullptr);delivered=true;});
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!delivered&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(std::chrono::milliseconds(25));
        if(!delivered)TerminateJobObject(p.job.h,1);
        transfer.join();SecureZeroMemory(config.data(),config.size());writer.close();
        if(!sent||written!=config.size())throw std::runtime_error("Core config delivery failed");
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
}
GatewayPhase NativeGateway::poll(){auto& p=*p_;
    if(p.native_socks){
        if(p.native_socks->healthy()){p.phase=GatewayPhase::listening;return p.phase;}
        if(p.native_socks->done()||p.phase==GatewayPhase::listening||std::chrono::steady_clock::now()>p.deadline)p.fail("Нативный SOCKS5: локальный слушатель остановлен");
        return p.phase;
    }
    if(!p.pending_pool.empty()){
        try{
            if(!p.pool_bridge)throw std::runtime_error("Pool bridge disappeared");
            auto state=p.pool_bridge->poll();if(state==GatewayPhase::starting)return p.phase;
            if(state!=GatewayPhase::listening)throw std::runtime_error("Pool alternate bridge unavailable: "+p.pool_bridge->error());
            auto profiles=std::move(p.pending_pool);p.pending_pool.clear();std::size_t n=0;
            for(auto& profile:profiles)if(profile.requires_singbox())profile=p.pool_bridge->local_profile(n++);
            auto exe=std::move(p.pending_pool_exe);p.pending_pool_exe.clear();start_pool_bound(exe,profiles);
        }catch(const std::exception& e){p.fail(e.what());return p.phase;}
    }
    if(p.pool_bridge&&p.pool_bridge->poll()!=GatewayPhase::listening){p.fail("Pool alternate bridge disconnected; listener stopped");return p.phase;}
    if(p.phase==GatewayPhase::starting||p.phase==GatewayPhase::listening){
    if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("Network core process exited");return p.phase;}
    if(!p.rotation_slots.empty()){
        if(std::all_of(p.rotation_slots.begin(),p.rotation_slots.end(),[&](auto port){return listener_owned(port,p.pid);})&&std::all_of(p.rating_ports.begin(),p.rating_ports.end(),[&](auto port){return listener_owned(port,p.pid);})){
            try{if(!p.rotation_front){
                if(p.score_mode){p.rating=std::make_shared<Impl::RatingSession>();p.rating->stats.resize(p.rating_ports.size());}
                p.rotation_front=std::make_unique<RotationFront>(p.rotation_slots,p.process.h,p.pid,p.rotation_seconds,p.rating?p.rating->preferred:nullptr,p.rating?p.rating->tick:nullptr);
                p.port=p.rotation_front->port();
                if(p.rating){
                    std::vector<GatewayProbeBinding> bindings;bindings.reserve(p.rating_ports.size());
                    for(auto port:p.rating_ports){HANDLE duplicate=nullptr;if(!DuplicateHandle(GetCurrentProcess(),p.process.h,GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS))throw std::runtime_error("Rating child not bound");
                        std::shared_ptr<void> process(duplicate,[](void* h){if(h)CloseHandle(h);});GatewayProbeBinding binding(port,p.pid,p.user,p.pass,std::move(process));if(!binding.valid())throw std::runtime_error("Rating listener invalid");bindings.push_back(std::move(binding));}
                    const auto fixture=p.pool_fixture;auto state=p.rating;
                    p.rating_worker=std::jthread([bindings=std::move(bindings),state,fixture](std::stop_token stop)mutable{
                        try{
                            const auto target=Url::parse(fixture?"http://probe.contour.invalid/health":"https://www.gstatic.com/generate_204");
                            auto epoch=std::chrono::steady_clock::now();ScoreSelection selector;
                            while(!stop.stop_requested()){
                                std::vector<ProfileHealth> results(bindings.size());std::atomic_size_t next{0};std::vector<std::jthread> workers;workers.reserve(3);
                                for(std::size_t n=0;n<std::min<std::size_t>(3,bindings.size());++n)workers.emplace_back([&](std::stop_token){for(;;){auto i=next.fetch_add(1);if(i>=bindings.size()||stop.stop_requested())break;try{results[i]=probe_gateway_binding(bindings[i],target,204,"",stop);}catch(...){results[i].state=ProfileHealthState::unavailable;}}});
                                for(auto& worker:workers)if(worker.joinable())worker.join();
                                if(stop.stop_requested())break;auto elapsed=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-epoch).count());
                                {std::lock_guard lock(state->mutex);state->now_ms=elapsed;for(std::size_t i=0;i<results.size();++i){const auto& r=results[i];auto outcome=r.state==ProfileHealthState::reachable?RatingOutcome::success:r.state==ProfileHealthState::cancelled?RatingOutcome::inconclusive:RatingOutcome::failure;state->stats[i].record({outcome,elapsed,r.latency_ms,target.secure()&&outcome==RatingOutcome::success});}
                                    auto chosen=selector.choose(state->stats,elapsed);state->preferred->store(chosen?static_cast<int>(*chosen):-1);state->tick->store(GetTickCount64());}
                                auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(fixture?1:30);while(!stop.stop_requested()&&std::chrono::steady_clock::now()<limit)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                            }
                        }catch(...){}
                        state->preferred->store(-1);
                    });
                }
            }if(!p.rotation_front->healthy())throw std::runtime_error("Rotation front ownership lost");p.phase=GatewayPhase::listening;}catch(const std::exception& e){p.fail(e.what());}
        }else if(p.phase==GatewayPhase::listening||std::chrono::steady_clock::now()>p.deadline)p.fail("Rotation slot ownership lost");
        return p.phase;
    }
    if(listener_owned(p.port,p.pid)&&std::all_of(p.endpoints.begin(),p.endpoints.end(),[&](const auto& e){return listener_owned(e.port,p.pid);}))p.phase=GatewayPhase::listening;
    else if(p.phase==GatewayPhase::listening||std::chrono::steady_clock::now()>p.deadline)p.fail("Network core loopback listener not confirmed");
    }return p.phase;}
GatewayProfile NativeGateway::local_profile(std::size_t index)const{
    const auto& p=*p_;if(p.phase!=GatewayPhase::listening||index>=p.endpoints.size()||p.endpoints[index].ingress!=GatewayIngress::socks5)throw std::runtime_error("Native bridge listener not ready");
    const auto& e=p.endpoints[index];return GatewayProfile::parse("socks5://"+e.user+":"+e.password+"@127.0.0.1:"+std::to_string(e.port));
}
unsigned short NativeGateway::port()const{return p_->port;}
std::string NativeGateway::user()const{return p_->user;}
std::string NativeGateway::password()const{return p_->pass;}
std::string NativeGateway::error()const{return p_->error;}
std::optional<std::size_t> NativeGateway::rotation_slot()const noexcept {if(p_->phase!=GatewayPhase::listening||!p_->rotation_front)return {};return p_->rotation_front->slot();}
std::optional<NativeGateway::RatingSnapshot> NativeGateway::rating_snapshot()const{auto state=p_->rating;if(!state)return {};std::lock_guard lock(state->mutex);RatingSnapshot snapshot;snapshot.ratings=state->stats;const auto tick=state->tick->load();const auto now=GetTickCount64();snapshot.now_ms=state->now_ms+(tick&&now>=tick?now-tick:0);auto i=state->preferred->load();if(tick&&now>=tick&&now-tick<=180000&&i>=0&&static_cast<std::size_t>(i)<snapshot.ratings.size())snapshot.preferred=static_cast<std::size_t>(i);return snapshot;}
std::optional<GatewayProbeBinding> NativeGateway::probe_binding()const{
    const auto& p=*p_;if(p.phase!=GatewayPhase::listening||!p.socks_ingress||p.user.empty()||p.pass.empty())return {};
    if(p.native_socks){
        if(!p.native_socks->healthy())return {};
        HANDLE handle=nullptr;if(!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&handle,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0))return {};
        std::shared_ptr<void> process(handle,[](void* h){if(h)CloseHandle(h);});
        GatewayProbeBinding binding(p.port,GetCurrentProcessId(),p.user,p.pass,std::move(process),p.native_socks->lease());
        if(!binding.valid())return {};return std::optional<GatewayProbeBinding>(std::move(binding));
    }
    if(!p.process.h)return {};
    auto owner=p.rotation_front?GetCurrentProcessId():p.pid;auto handle=p.rotation_front?GetCurrentProcess():p.process.h;
    if(!listener_owned(p.port,owner)||(p.rotation_front&&!p.rotation_front->healthy()))return {};
    HANDLE duplicate=nullptr;if(!DuplicateHandle(GetCurrentProcess(),handle,GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS))return {};
    std::shared_ptr<void> process(duplicate,[](void* h){if(h)CloseHandle(h);});GatewayProbeBinding binding(p.port,owner,p.user,p.pass,std::move(process),p.rotation_front?p.rotation_front->lease():nullptr);if(!binding.valid())return {};return std::optional<GatewayProbeBinding>(std::move(binding));
}
namespace {
bool socks_ready(unsigned short port,DWORD pid){
    if(!listener_owned(port,pid))return false;
    Winsock w;Socket s;s.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.s==INVALID_SOCKET)return false;
    DWORD ms=150;setsockopt(s.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));
    setsockopt(s.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
    if(connect(s.s,reinterpret_cast<const sockaddr*>(&a),sizeof(a))!=0)return false;
    const char hello[]={5,1,0};
    if(send(s.s,hello,3,0)!=3)return false;
    char response[2]{};int got=0;
    while(got<2){int count=recv(s.s,response+got,2-got,0);if(count<=0)return false;got+=count;}
    return response[0]==5&&response[1]==0&&listener_owned(port,pid);
}
}
struct NativeDpi::Impl {
    Handle process,job;DWORD pid=0;unsigned short port=0;std::shared_ptr<std::atomic_bool> lease;
    GatewayPhase phase=GatewayPhase::off;std::string error;std::chrono::steady_clock::time_point deadline;
    void stop() noexcept {
        if(lease)lease->store(false);lease.reset();
        if(job.h)TerminateJobObject(job.h,0);
        if(process.h)WaitForSingleObject(process.h,1500);
        process.close();job.close();pid=0;port=0;phase=GatewayPhase::off;error.clear();
    }
    void fail(const std::string& message){stop();phase=GatewayPhase::error;error=message;}
};
NativeDpi::NativeDpi():p_(std::make_unique<Impl>()){}
NativeDpi::~NativeDpi(){stop();}
void NativeDpi::stop() noexcept {p_->stop();}
std::vector<std::pair<DpiStrategy,std::string>> dpi_strategies(){return {
    {DpiStrategy::split1,"Split 1"},{DpiStrategy::split2,"Split 2"},{DpiStrategy::split3,"Split 3"},
    {DpiStrategy::sni1,"Split SNI +1"},{DpiStrategy::sni3,"Split SNI +3"},
    {DpiStrategy::tls1,"TLS record SNI +1"},{DpiStrategy::tls5,"TLS record SNI +5"},
    {DpiStrategy::tls_split,"TLS record + Split"},{DpiStrategy::win_disorder,"Split + Disorder (Windows)"},
    {DpiStrategy::split5,"Split 5"},
    {DpiStrategy::sni2,"Split SNI +2"},
    {DpiStrategy::sni5,"Split SNI +5"},
    {DpiStrategy::sni_mid,"Split SNI middle"},
    {DpiStrategy::tls2,"TLS record SNI +2"},
    {DpiStrategy::tls3,"TLS record SNI +3"},
    {DpiStrategy::tls_mid,"TLS record SNI middle"},
    {DpiStrategy::disorder1,"Disorder 1"},
    {DpiStrategy::disorder_sni,"Disorder SNI +1"},
    {DpiStrategy::disorder_sni3,"Disorder SNI +3"},
    {DpiStrategy::oob1,"OOB 1"},
    {DpiStrategy::oob_sni,"OOB SNI +1"},
    {DpiStrategy::disoob1,"Disorder OOB 1"},
    {DpiStrategy::disoob_sni,"Disorder OOB SNI +3"},
    {DpiStrategy::tls_split3,"TLS + Split SNI +3"},
    {DpiStrategy::tls_disorder,"TLS + Disorder SNI"},
    {DpiStrategy::fake4,"Fake TTL 4"},
    {DpiStrategy::fake6,"Fake TTL 6"},
    {DpiStrategy::fake8,"Fake TTL 8"},
    {DpiStrategy::fake10,"Fake TTL 10"},
    {DpiStrategy::fake_split6,"Fake TTL 6 + Split"},
    {DpiStrategy::fake_disorder8,"Fake TTL 8 + Disorder"},
    {DpiStrategy::fake_sni6,"Fake SNI TTL 6"}
};}
DpiOptions dpi_options(DpiStrategy strategy){
    switch(strategy){
    case DpiStrategy::split1:return {"1",{},{}};
    case DpiStrategy::split2:return {"2",{},{}};
    case DpiStrategy::split3:return {"3",{},{}};
    case DpiStrategy::sni1:return {"1+s",{},{}};
    case DpiStrategy::sni3:return {"3+s",{},{}};
    case DpiStrategy::tls1:return {{},"1+s",{}};
    case DpiStrategy::tls5:return {{},"5+s",{}};
    case DpiStrategy::tls_split:return {"1+s","1+s",{}};
    case DpiStrategy::win_disorder:return {"1+s",{},"3+s"};
    case DpiStrategy::split5:{DpiOptions options;options.split="5";return options;}
    case DpiStrategy::sni2:{DpiOptions options;options.split="2+s";return options;}
    case DpiStrategy::sni5:{DpiOptions options;options.split="5+s";return options;}
    case DpiStrategy::sni_mid:{DpiOptions options;options.split="0+sm";return options;}
    case DpiStrategy::tls2:{DpiOptions options;options.tls_record="2+s";return options;}
    case DpiStrategy::tls3:{DpiOptions options;options.tls_record="3+s";return options;}
    case DpiStrategy::tls_mid:{DpiOptions options;options.tls_record="1+sm";return options;}
    case DpiStrategy::disorder1:{DpiOptions options;options.disorder="1";return options;}
    case DpiStrategy::disorder_sni:{DpiOptions options;options.disorder="1+s";return options;}
    case DpiStrategy::disorder_sni3:{DpiOptions options;options.disorder="3+s";return options;}
    case DpiStrategy::oob1:{DpiOptions options;options.oob="1";return options;}
    case DpiStrategy::oob_sni:{DpiOptions options;options.oob="1+s";return options;}
    case DpiStrategy::disoob1:{DpiOptions options;options.disoob="1";return options;}
    case DpiStrategy::disoob_sni:{DpiOptions options;options.disoob="3+s";return options;}
    case DpiStrategy::tls_split3:{DpiOptions options;options.tls_record="1+s";options.split="3+s";return options;}
    case DpiStrategy::tls_disorder:{DpiOptions options;options.tls_record="1+s";options.disorder="1+s";return options;}
    case DpiStrategy::fake4:{DpiOptions options;options.fake="-1";options.fake_ttl="4";return options;}
    case DpiStrategy::fake6:{DpiOptions options;options.fake="-1";options.fake_ttl="6";return options;}
    case DpiStrategy::fake8:{DpiOptions options;options.fake="-1";options.fake_ttl="8";return options;}
    case DpiStrategy::fake10:{DpiOptions options;options.fake="-1";options.fake_ttl="10";return options;}
    case DpiStrategy::fake_split6:{DpiOptions options;options.fake="-1";options.fake_ttl="6";options.split="1+s";return options;}
    case DpiStrategy::fake_disorder8:{DpiOptions options;options.fake="-1";options.fake_ttl="8";options.disorder="1+s";return options;}
    case DpiStrategy::fake_sni6:{DpiOptions options;options.fake="-1";options.fake_ttl="6";options.fake_sni="www.google.com";return options;}
    }
    throw std::invalid_argument("Invalid DPI strategy");
}
namespace {
using DpiMember=std::string DpiOptions::*;
struct DpiOptionDef {const char* name;char short_name;DpiMember field;};
constexpr std::array<DpiOptionDef,12> dpi_option_defs={{{"tlsrec",'r',&DpiOptions::tls_record},{"split",'s',&DpiOptions::split},{"disorder",'d',&DpiOptions::disorder},{"oob",'o',&DpiOptions::oob},{"disoob",'q',&DpiOptions::disoob},{"fake",'f',&DpiOptions::fake},{"ttl",'t',&DpiOptions::fake_ttl},{"fake-sni",'n',&DpiOptions::fake_sni},{"proto",'K',&DpiOptions::protocol},{"mod-http",'M',&DpiOptions::http_mod},{"tlsminor",'m',&DpiOptions::tls_minor},{"oob-data",'e',&DpiOptions::oob_byte}}};
unsigned dpi_number(std::string_view value,unsigned max,bool allow_zero=false){if(value.empty()||value.size()>4||(value.size()>1&&value.front()=='0'))throw std::invalid_argument("Invalid DPI decimal value");unsigned result=0;for(auto c:value){if(c<'0'||c>'9')throw std::invalid_argument("Invalid DPI decimal value");result=result*10+unsigned(c-'0');}if(result>max||(!allow_zero&&!result))throw std::invalid_argument("DPI numeric value out of range");return result;}
void check_pos(const std::string& value){
    if(value.empty())return;if(value.size()>24)throw std::invalid_argument("DPI position too long");
    std::string_view part=value;bool relative=false;auto plus=part.find('+');
    if(plus!=std::string_view::npos){auto flag=part.substr(plus+1);if(flag.empty()||flag.size()>2||std::string_view("shn").find(flag[0])==std::string_view::npos||(flag.size()==2&&std::string_view("em").find(flag[1])==std::string_view::npos))throw std::invalid_argument("Unsupported DPI offset modifier");relative=true;part=part.substr(0,plus);}
    auto colon=part.find(':');auto offset=part.substr(0,colon);if(offset.starts_with("-"))offset.remove_prefix(1);(void)dpi_number(offset,4096,relative);
    if(colon!=std::string_view::npos){part.remove_prefix(colon+1);colon=part.find(':');(void)dpi_number(part.substr(0,colon),8);if(colon!=std::string_view::npos){part.remove_prefix(colon+1);(void)dpi_number(part,4096,true);}}
}
void check_choices(const std::string& value,std::string_view allowed){if(value.empty())return;std::set<char> seen;for(std::size_t i=0;i<value.size();i+=2){if(allowed.find(value[i])==std::string_view::npos||!seen.insert(value[i]).second||(i+1<value.size()&&(value[i+1]!=','||i+2>=value.size())))throw std::invalid_argument("Unsupported DPI option choice");}}
}
std::wstring dpi_arguments(const DpiOptions& options){
    if(options.passthrough){for(const auto& def:dpi_option_defs)if(!(options.*def.field).empty())throw std::invalid_argument("Untreated control cannot include DPI options");return {};}
    for(const auto* field:{&options.split,&options.tls_record,&options.disorder,&options.oob,&options.disoob,&options.fake})check_pos(*field);
    if(!options.fake_ttl.empty())(void)dpi_number(options.fake_ttl,64);
    if(!options.fake_sni.empty()){if(options.fake.empty()||options.fake_sni.size()>253||options.fake_sni.front()=='-'||!std::all_of(options.fake_sni.begin(),options.fake_sni.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'||c=='?'||c=='#'||c=='*';}))throw std::invalid_argument("Invalid fake SNI");}
    if(!options.fake_ttl.empty()&&options.fake.empty())throw std::invalid_argument("Fake TTL requires a fake position");
    check_choices(options.protocol,"th");check_choices(options.http_mod,"hdr");
    if(!options.tls_minor.empty())(void)dpi_number(options.tls_minor,255);
    if(!options.oob_byte.empty()&&(options.oob.empty()&&options.disoob.empty()||options.oob_byte.size()!=1||!((options.oob_byte.front()>='0'&&options.oob_byte.front()<='9')||(options.oob_byte.front()>='a'&&options.oob_byte.front()<='z')||(options.oob_byte.front()>='A'&&options.oob_byte.front()<='Z'))))throw std::invalid_argument("OOB byte must be one ASCII alphanumeric and require OOB");
    if(options.split.empty()&&options.tls_record.empty()&&options.disorder.empty()&&options.oob.empty()&&options.disoob.empty()&&options.fake.empty()&&options.http_mod.empty()&&options.tls_minor.empty())throw std::invalid_argument("At least one DPI treatment is required");
    std::wstring out;
    for(const auto& def:dpi_option_defs){const auto& value=options.*def.field;if(value.empty())continue;out+=L" --";for(const char* p=def.name;*p;++p)out+=static_cast<wchar_t>(*p);out+=L' ';out.append(value.begin(),value.end());}
    return out;
}
DpiOptions parse_dpi_arguments(const std::string& text){
    if(text.empty()||text.size()>4096)throw std::invalid_argument("DPI command length invalid");
    std::vector<std::string> tokens;std::istringstream input(text);std::string token;while(input>>token)tokens.push_back(token);DpiOptions result;std::set<std::string> seen;
    for(std::size_t i=0;i<tokens.size();++i){auto raw=tokens[i];const DpiOptionDef* found=nullptr;std::string value;
        for(const auto& def:dpi_option_defs){auto long_name=std::string("--")+def.name;if(raw==long_name){found=&def;break;}if(raw.starts_with(long_name+"=")){found=&def;value=raw.substr(long_name.size()+1);break;}
            if(raw.size()>=2&&raw[0]=='-'&&raw[1]==def.short_name){found=&def;value=raw.substr(2);break;}}
        if(!found)throw std::invalid_argument("Unsupported or reserved DPI argument");
        if(!seen.insert(found->name).second)throw std::invalid_argument("Duplicate DPI argument; use the constructor");
        if(value.empty()){if(++i>=tokens.size())throw std::invalid_argument("DPI argument missing value");value=tokens[i];}
        result.*found->field=std::move(value);
    }(void)dpi_arguments(result);return result;
}
Json dpi_options_json(const DpiOptions& options){Json result=Json::object();if(options.passthrough)result["passthrough"]=true;for(const auto& def:dpi_option_defs)if(!(options.*def.field).empty())result[def.name]=options.*def.field;return result;}
DpiOptions dpi_options_from_json(const Json& value){DpiOptions result;result.passthrough=value.value("passthrough",false);for(const auto& def:dpi_option_defs)result.*def.field=value.value(def.name,std::string{});if(result.tls_record.empty())result.tls_record=value.value("tls_record",std::string{});(void)dpi_arguments(result);return result;}
void NativeDpi::start(const std::filesystem::path& exe,DpiStrategy strategy){
    try{start(exe,dpi_options(strategy));}catch(const std::exception& e){p_->fail(e.what());}
}
void NativeDpi::start(const std::filesystem::path& exe,const DpiOptions& options){
    stop();auto& p=*p_;
    try{
        const auto args=dpi_arguments(options);
        if(!exe.is_absolute())throw std::runtime_error("Bundled DPI path invalid");
        Handle checked;checked.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked.h==INVALID_HANDLE_VALUE||!verify_native_file(checked.h,"eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4"))
            throw std::runtime_error("ByeDPI 0.17.3 missing or SHA-256 mismatch");
        p.port=free_port();
        p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("DPI job creation failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("DPI supervision failed");
        std::wstring command=L"\""+exe.wstring()+L"\" --ip 127.0.0.1 --port "+std::to_wstring(p.port)+args;
        STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION proc{};
        if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&start,&proc))
            throw std::runtime_error("DPI process launch failed (Windows "+std::to_string(GetLastError())+")");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("DPI supervision failed");}
        if(ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("DPI resume failed");
        p.lease=std::make_shared<std::atomic_bool>(true);
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    }catch(const std::exception& e){p.fail(e.what());}
}
GatewayPhase NativeDpi::poll(){
    auto& p=*p_;if(p.phase!=GatewayPhase::starting&&p.phase!=GatewayPhase::listening)return p.phase;
    try{
        if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("DPI process exited");return p.phase;}
        if(p.phase==GatewayPhase::starting){
            if(socks_ready(p.port,p.pid))p.phase=GatewayPhase::listening;
            else if(std::chrono::steady_clock::now()>p.deadline)p.fail("DPI SOCKS5 handshake not confirmed");
        }else if(!listener_owned(p.port,p.pid))p.fail("DPI listener lost");
    }catch(const std::exception& e){p.fail(e.what());}
    return p.phase;
}
unsigned short NativeDpi::port()const{return p_->port;}
std::string NativeDpi::error()const{return p_->error;}
std::optional<GatewayProbeBinding> NativeDpi::probe_binding()const{
    const auto& p=*p_;if(p.phase!=GatewayPhase::listening||!p.process.h||!p.lease||!p.lease->load()||!listener_owned(p.port,p.pid))return {};
    HANDLE duplicate=nullptr;if(!DuplicateHandle(GetCurrentProcess(),p.process.h,GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS))return {};
    std::shared_ptr<void> process(duplicate,[](void* h){if(h)CloseHandle(h);});
    GatewayProbeBinding binding(p.port,p.pid,{}, {},std::move(process),p.lease,false);if(!binding.valid())return {};return std::optional<GatewayProbeBinding>(std::move(binding));
}

namespace {
struct LocalMemory {HLOCAL value=nullptr;~LocalMemory(){if(value)LocalFree(value);}};
std::vector<unsigned char> current_user(){
    Handle token;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.h))throw std::runtime_error("Windows user token unavailable");
    DWORD bytes=0;GetTokenInformation(token.h,TokenUser,nullptr,0,&bytes);if(!bytes||bytes>65536)throw std::runtime_error("Windows SID unavailable");
    std::vector<unsigned char> value(bytes);if(!GetTokenInformation(token.h,TokenUser,value.data(),bytes,&bytes))throw std::runtime_error("Windows SID unavailable");
    return value;
}
void private_directory(const std::filesystem::path& path){
    if(!path.is_absolute()||path.filename().empty())throw std::runtime_error("Invalid private data path");
    auto user=current_user();auto sid=reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
    LPWSTR sid_string=nullptr;if(!ConvertSidToStringSidW(sid,&sid_string))throw std::runtime_error("SID conversion failed");
    LocalMemory sid_memory{sid_string};
    std::wstring dacl=L"O:"+std::wstring(sid_string)+L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;"+std::wstring(sid_string)+L")";
    PSECURITY_DESCRIPTOR raw=nullptr;if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(dacl.c_str(),SDDL_REVISION_1,&raw,nullptr))throw std::runtime_error("Private directory ACL creation failed");
    LocalMemory sec{raw};SECURITY_ATTRIBUTES sa{sizeof(sa),raw,FALSE};
    if(!CreateDirectoryW(path.c_str(),&sa)&&GetLastError()!=ERROR_ALREADY_EXISTS)throw std::runtime_error("Private directory creation failed");
    Handle dir;dir.h=CreateFileW(path.c_str(),READ_CONTROL,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if(dir.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(dir.h,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))throw std::runtime_error("Private directory is not an ordinary directory");
    PSID owner=nullptr;PACL acl=nullptr;PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(GetSecurityInfo(dir.h,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,nullptr,&acl,nullptr,&descriptor)!=ERROR_SUCCESS)throw std::runtime_error("Private directory ACL verification failed");
    LocalMemory sd{descriptor};SECURITY_DESCRIPTOR_CONTROL control{};DWORD rev=0;
    if(!owner||!EqualSid(owner,sid)||!acl||!GetSecurityDescriptorControl(descriptor,&control,&rev)||(control&SE_DACL_PROTECTED)==0)throw std::runtime_error("Private directory must be owned by this user and protected");
    std::array<unsigned char,SECURITY_MAX_SID_SIZE> sy{};DWORD sy_size=static_cast<DWORD>(sy.size());if(!CreateWellKnownSid(WinLocalSystemSid,nullptr,sy.data(),&sy_size))throw std::runtime_error("System SID unavailable");
    bool owner_allowed=false;
    for(DWORD i=0;i<acl->AceCount;++i){
        void* ace=nullptr;if(!GetAce(acl,i,&ace)||reinterpret_cast<ACE_HEADER*>(ace)->AceType!=ACCESS_ALLOWED_ACE_TYPE)throw std::runtime_error("Unexpected private directory ACL");
        auto* entry=reinterpret_cast<ACCESS_ALLOWED_ACE*>(ace);auto ace_sid=&entry->SidStart;
        if(EqualSid(ace_sid,sid))owner_allowed=true;
        else if(!EqualSid(ace_sid,sy.data()))throw std::runtime_error("Private directory accessible by another account");
    }
    if(!owner_allowed)throw std::runtime_error("Private directory owner lacks access");
    std::size_t entries=0;for(const auto& entry:std::filesystem::recursive_directory_iterator(path)){
        if(++entries>50000)throw std::runtime_error("Private directory entry limit");
        auto attributes=GetFileAttributesW(entry.path().c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Private directory contains an unsafe reparse point");
    }
}
std::string control_cookie(const std::filesystem::path& path){
    Handle file;file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file.h==INVALID_HANDLE_VALUE)return {};
    BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||info.nFileSizeHigh||info.nFileSizeLow!=32)return {};
    std::array<unsigned char,32> bytes{};DWORD n=0;if(!ReadFile(file.h,bytes.data(),32,&n,nullptr)||n!=32)return {};
    std::string hex;for(auto x:bytes){hex+="0123456789abcdef"[x>>4];hex+="0123456789abcdef"[x&15];}SecureZeroMemory(bytes.data(),bytes.size());return hex;
}
bool control_send(SOCKET s,const std::string& value){
    std::string wire=value+"\r\n";std::size_t sent=0;
    while(sent<wire.size()){int n=send(s,wire.data()+sent,static_cast<int>(wire.size()-sent),0);if(n<=0){SecureZeroMemory(wire.data(),wire.size());return false;}sent+=n;}
    SecureZeroMemory(wire.data(),wire.size());return true;
}
std::string control_command(SOCKET s,const std::string& command){
    if(!control_send(s,command))return {};
    std::string result,line;auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(900);
    while(result.size()<16384&&std::chrono::steady_clock::now()<until){
        char c;int n=recv(s,&c,1,0);if(n!=1)return {};line.push_back(c);
        if(line.size()>4096)return {};
        if(c=='\n'){
            if(line.size()<5||line.substr(0,3)!="250")return {};
            bool last=line[3]==' ';result+=line;line.clear();if(last)return result;
        }
    }return {};
}
std::string tor_control(unsigned short port,DWORD pid,const std::filesystem::path& cookie,const std::string& command){
    if(!listener_owned(port,pid))return {};
    auto secret=control_cookie(cookie);if(secret.empty())return {};
    Winsock w;Socket s;s.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.s==INVALID_SOCKET)return {};
    DWORD ms=250;setsockopt(s.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));setsockopt(s.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(port);
    if(connect(s.s,reinterpret_cast<const sockaddr*>(&addr),sizeof(addr)))return {};
    auto auth="AUTHENTICATE "+secret;SecureZeroMemory(secret.data(),secret.size());
    auto response=control_command(s.s,auth);SecureZeroMemory(auth.data(),auth.size());
    if(response.empty()||!listener_owned(port,pid))return {};
    return control_command(s.s,command);
}
std::wstring quoted(const std::filesystem::path& path){return L"\""+path.wstring()+L"\"";}
}
struct NativeTor::Impl {
    Handle process,job,config;DWORD pid=0;unsigned short socks=0,control=0;bool requested=false,network_enabled=false;int progress=0;
    TorPhase phase=TorPhase::off;std::string error;std::filesystem::path cookie;std::chrono::steady_clock::time_point deadline,last_check;
    void stop() noexcept{
        if(process.h&&control&&pid){
            try{tor_control(control,pid,cookie,"SIGNAL SHUTDOWN");}catch(...){}
            WaitForSingleObject(process.h,1200);
        }
        if(job.h)TerminateJobObject(job.h,0);
        if(process.h)WaitForSingleObject(process.h,1500);
        process.close();job.close();config.close();pid=0;socks=control=0;progress=0;requested=network_enabled=false;phase=TorPhase::off;error.clear();
    }
    void fail(const std::string& message){stop();phase=TorPhase::error;error=message;}
};
NativeTor::NativeTor():p_(std::make_unique<Impl>()){}
NativeTor::~NativeTor(){stop();}
void NativeTor::stop() noexcept{p_->stop();}
void NativeTor::start(const std::filesystem::path& exe,const std::filesystem::path& data,bool enable_network){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute())throw std::runtime_error("Bundled Tor path invalid");
        Handle verified;verified.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(verified.h==INVALID_HANDLE_VALUE||!verify_native_file(verified.h,"67a4e82af0ff88e04d0cda06d185ce9f140001f182d485295f6e0442925abf43"))throw std::runtime_error("Tor 0.4.9.18 missing or SHA-256 mismatch");
        private_directory(data);
        auto conf=data/L"contour-empty.torrc";p.cookie=data/L"control_auth_cookie";
        p.config.h=CreateFileW(conf.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION cfg{};
        if(p.config.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(p.config.h,&cfg)||(cfg.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||cfg.nFileSizeLow||cfg.nFileSizeHigh)throw std::runtime_error("Unexpected Tor configuration file");
        p.control=free_port();if(enable_network){do{p.socks=free_port();}while(p.socks==p.control);}
        p.requested=enable_network;p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("Tor job creation failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("Tor supervision failed");
        // DisableNetwork stays on until the exact child control listener and cookie are verified.
        std::wstring command=quoted(exe)+L" -f "+quoted(conf)+L" --DataDirectory "+quoted(data)+L" --DisableNetwork 1 --ClientOnly 1 --SafeSocks 1 --SocksPort "+(enable_network?L"127.0.0.1:"+std::to_wstring(p.socks):L"0")+L" --ControlPort 127.0.0.1:"+std::to_wstring(p.control)+L" --CookieAuthentication 1 --CookieAuthFile "+quoted(p.cookie)+L" --Log \"notice stdout\"";
        STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION proc{};
        if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&startup,&proc))throw std::runtime_error("Tor launch failed");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("Tor supervision failed");}
        if(ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("Tor resume failed");
        p.phase=TorPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);p.last_check={};
    }catch(const std::exception& e){p.fail(e.what());}
}
TorPhase NativeTor::poll(){
    auto& p=*p_;if(p.phase==TorPhase::off||p.phase==TorPhase::error)return p.phase;
    try{
        if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("Tor process exited");return p.phase;}
        auto now=std::chrono::steady_clock::now();if(now-p.last_check<std::chrono::milliseconds(750))return p.phase;p.last_check=now;
        if(p.phase==TorPhase::starting){
            auto state=tor_control(p.control,p.pid,p.cookie,"GETCONF DisableNetwork");
            if(state.find("DisableNetwork=1")==std::string::npos){if(now>p.deadline)p.fail("Tor authenticated control not confirmed");return p.phase;}
            if(!p.requested){p.phase=TorPhase::offline_test;return p.phase;}
            if(tor_control(p.control,p.pid,p.cookie,"SETCONF DisableNetwork=0").empty()){p.fail("Tor network enable failed");return p.phase;}
            p.network_enabled=true;p.phase=TorPhase::bootstrapping;p.deadline=now+std::chrono::minutes(3);
        }
        auto state=tor_control(p.control,p.pid,p.cookie,"GETINFO status/bootstrap-phase");
        auto pos=state.find("PROGRESS=");
        if(pos==std::string::npos){if(p.phase==TorPhase::ready||p.phase==TorPhase::offline_test||now>p.deadline)p.fail("Tor bootstrap status unavailable");return p.phase;}
        auto begin=pos+9,end=begin;while(end<state.size()&&state[end]>='0'&&state[end]<='9')++end;
        if(end==begin||end-begin>3)throw std::runtime_error("Invalid Tor bootstrap status");
        int progress=std::stoi(state.substr(begin,end-begin));if(progress>100)throw std::runtime_error("Invalid Tor bootstrap percentage");
        p.progress=progress;
        if(!p.requested){if(progress!=0)p.fail("Tor offline fixture unexpectedly bootstrapped");return p.phase;}
        if(progress==100&&socks_ready(p.socks,p.pid))p.phase=TorPhase::ready;
        else if(p.phase==TorPhase::ready||now>p.deadline)p.fail("Tor bootstrap or SOCKS readiness lost");
    }catch(const std::exception& e){p.fail(e.what());}
    return p.phase;
}
int NativeTor::bootstrap_percent()const{return p_->progress;}
unsigned short NativeTor::port()const{return p_->phase==TorPhase::ready?p_->socks:0;}
std::string NativeTor::error()const{return p_->error;}

namespace {
void empty_config(Handle& file,const std::filesystem::path& path){
    file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if(file.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||info.nFileSizeLow||info.nFileSizeHigh)throw std::runtime_error("Unexpected I2P configuration file");
}
void offline_reseed_zip(Handle& checked,const std::filesystem::path& path){
    const std::array<unsigned char,22> zip{'P','K',5,6};
    {Handle created;created.h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(created.h!=INVALID_HANDLE_VALUE){DWORD written=0;if(!WriteFile(created.h,zip.data(),static_cast<DWORD>(zip.size()),&written,nullptr)||written!=zip.size())throw std::runtime_error("Offline I2P fixture creation failed");}
    else if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)throw std::runtime_error("Offline I2P fixture unavailable");}
    checked.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};std::array<unsigned char,22> actual{};DWORD read=0;
    if(checked.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(checked.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||info.nFileSizeHigh||info.nFileSizeLow!=zip.size()||!ReadFile(checked.h,actual.data(),static_cast<DWORD>(actual.size()),&read,nullptr)||read!=actual.size()||actual!=zip)throw std::runtime_error("Unexpected offline reseed data");
}
std::vector<wchar_t> event_environment(const std::wstring& name){
    LPWCH env=GetEnvironmentStringsW();if(!env)throw std::runtime_error("I2P environment unavailable");
    struct Env {LPWCH p;~Env(){FreeEnvironmentStringsW(p);}} owner{env};
    std::vector<std::wstring> rows;
    for(auto p=env;*p;p+=std::wcslen(p)+1){std::wstring value=p;auto end=value.find(L'=');if(end==std::wstring::npos||CompareStringOrdinal(value.c_str(),static_cast<int>(end),L"CONTOUR_I2P_STOP_EVENT",static_cast<int>(std::wcslen(L"CONTOUR_I2P_STOP_EVENT")),TRUE)!=CSTR_EQUAL)rows.push_back(std::move(value));}
    rows.push_back(L"CONTOUR_I2P_STOP_EVENT="+name);
    std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return CompareStringOrdinal(a.c_str(),static_cast<int>(a.size()),b.c_str(),static_cast<int>(b.size()),TRUE)==CSTR_LESS_THAN;});
    std::vector<wchar_t> result;
    for(const auto& row:rows){result.insert(result.end(),row.begin(),row.end());result.push_back(0);}result.push_back(0);return result;
}
std::wstring i2p_event_name(){
    GUID g{};wchar_t value[40]{};if(FAILED(CoCreateGuid(&g))||!StringFromGUID2(g,value,40))throw std::runtime_error("I2P event identity");
    return L"Local\\ContourI2pStop-"+std::wstring(value);
}
void verify_i2p_certs(const std::filesystem::path& root,std::vector<std::unique_ptr<Handle>>& locks){
    if(i2p_certificates.empty()||!std::filesystem::is_directory(root))throw std::runtime_error("Verified I2P certificates unavailable");
    std::set<std::wstring> files;
    for(const auto& entry:std::filesystem::recursive_directory_iterator(root)){
        auto attrs=GetFileAttributesW(entry.path().c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("I2P certificate reparse point");
        if(!(attrs&FILE_ATTRIBUTE_DIRECTORY))files.insert(entry.path().lexically_relative(root).generic_wstring());
    }
    if(files.size()!=i2p_certificates.size())throw std::runtime_error("I2P certificate manifest mismatch");
    for(const auto& [relative,sha]:i2p_certificates){
        if(!files.contains(relative))throw std::runtime_error("I2P certificate missing");
        auto checked=std::make_unique<Handle>();auto path=root/relative;
        checked->h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(checked->h==INVALID_HANDLE_VALUE||!verify_native_file(checked->h,sha))throw std::runtime_error("I2P certificate SHA-256 mismatch");
        locks.push_back(std::move(checked));
    }
}
}
struct NativeI2p::Impl {
    Handle process,job,event,config,tunnels,reseed;std::vector<std::unique_ptr<Handle>> certs;
    DWORD pid=0;unsigned short port=0;GatewayPhase phase=GatewayPhase::off;std::string error;std::chrono::steady_clock::time_point deadline;
    bool stop() noexcept{
        bool graceful=true;
        if(process.h&&WaitForSingleObject(process.h,0)==WAIT_TIMEOUT){
            graceful=event.h&&SetEvent(event.h)&&WaitForSingleObject(process.h,7000)==WAIT_OBJECT_0;
            if(!graceful&&job.h){TerminateJobObject(job.h,1);WaitForSingleObject(process.h,1500);}
        }
        process.close();job.close();event.close();config.close();tunnels.close();reseed.close();certs.clear();pid=0;port=0;
        phase=graceful?GatewayPhase::off:GatewayPhase::error;
        error=graceful?"":"I2P required forced shutdown; inspect local log";
        return graceful;
    }
    void fail(const std::string& msg){bool clean=stop();phase=GatewayPhase::error;error=clean?msg:msg+"; "+error;}
};
NativeI2p::NativeI2p():p_(std::make_unique<Impl>()){}
NativeI2p::~NativeI2p(){stop();}
bool NativeI2p::stop()noexcept{return p_->stop();}
void NativeI2p::start(const std::filesystem::path& exe,const std::filesystem::path& data,bool enable_network){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute()||std::string(i2p_binary_sha).empty())throw std::runtime_error("Headless I2P module not bundled");
        Handle checked;checked.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked.h==INVALID_HANDLE_VALUE||!verify_native_file(checked.h,i2p_binary_sha))throw std::runtime_error("Headless I2P executable SHA-256 mismatch");
        auto certroot=exe.parent_path()/L"certificates";verify_i2p_certs(certroot,p.certs);
        private_directory(data);auto conf=data/L"contour-empty.conf",tunnels=data/L"contour-tunnels.conf",reseed=data/L"contour-offline.zip";
        empty_config(p.config,conf);empty_config(p.tunnels,tunnels);if(!enable_network)offline_reseed_zip(p.reseed,reseed);
        p.port=free_port();auto name=i2p_event_name();SetLastError(ERROR_SUCCESS);p.event.h=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
        if(!p.event.h||GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("I2P shutdown event creation failed");
        auto env=event_environment(name);
        p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("I2P job creation failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("I2P supervision failed");
        std::wstring command=quoted(exe)+L" --datadir="+quoted(data)+L" --conf="+quoted(conf)+L" --tunconf="+quoted(tunnels)+L" --certsdir="+quoted(certroot)+
            L" --notransit --ntcp2.enabled=true --ntcp2.published=false --ssu2.enabled=false --upnp.enabled=false --nettime.enabled=false --nettime.frompeers=false --reseed.verify=true --http.enabled=false --httpproxy.enabled=false --socksproxy.enabled=true --socksproxy.address=127.0.0.1 --socksproxy.port="+std::to_wstring(p.port)+
            L" --socksproxy.outproxy.enabled=false --sam.enabled=false --bob.enabled=false --i2cp.enabled=false --i2pcontrol.enabled=false --log=file --loglevel=warn --logfile="+quoted(data/L"i2pd.log");
        if(!enable_network)command+=L" --address4=127.0.0.1 --addressbook.enabled=false --reseed.zipfile="+quoted(reseed);
        STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION proc{};
        if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,env.data(),exe.parent_path().c_str(),&start,&proc))throw std::runtime_error("I2P process launch failed");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("I2P supervision failed");}
        if(ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("I2P resume failed");
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+(enable_network?std::chrono::minutes(4):std::chrono::seconds(30));
    }catch(const std::exception& e){p.fail(e.what());}
}
GatewayPhase NativeI2p::poll(){
    auto& p=*p_;if(p.phase!=GatewayPhase::starting&&p.phase!=GatewayPhase::listening)return p.phase;
    try{if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("I2P process exited");return p.phase;}
        if(p.phase==GatewayPhase::starting){if(socks_ready(p.port,p.pid))p.phase=GatewayPhase::listening;else if(std::chrono::steady_clock::now()>p.deadline)p.fail("I2P SOCKS5 not ready; check local log");}
        else if(!listener_owned(p.port,p.pid))p.fail("I2P listener lost");
    }catch(const std::exception& e){p.fail(e.what());}return p.phase;
}
unsigned short NativeI2p::port()const{return p_->phase==GatewayPhase::listening?p_->port:0;}
std::string NativeI2p::error()const{return p_->error;}
std::filesystem::path bundled_i2p(){return bundled_xray().parent_path().parent_path()/L"i2p"/L"i2pd.exe";}
std::filesystem::path bundled_tor(){return bundled_xray().parent_path().parent_path()/L"tor"/L"tor"/L"tor.exe";}
std::filesystem::path bundled_dpi(){return bundled_xray().parent_path().parent_path()/L"dpi"/L"ciadpi.exe";}
std::filesystem::path bundled_xray(){std::vector<wchar_t> p(32768);auto n=GetModuleFileNameW(nullptr,p.data(),static_cast<DWORD>(p.size()));if(!n||n>=p.size())throw std::runtime_error("Application path unavailable");return std::filesystem::path(std::wstring(p.data(),n)).parent_path()/L"Modules"/L"xray"/L"xray.exe";}
}
