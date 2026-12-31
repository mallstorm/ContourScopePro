#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include <atomic>
#include <mutex>
#include <curl/curl.h>
#include "contour/raw_stream_win.hpp"
#include "contour/domain.hpp"
#include "contour/lan_plan.hpp"
#include "contour/platform.hpp"
#include <algorithm>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
void ensure(std::stop_token stop){if(stop.stop_requested())throw std::runtime_error("Отменено");}
template<typename T>void option(CURL* p,CURLoption name,T value){if(curl_easy_setopt(p,name,value)!=CURLE_OK)throw std::runtime_error("TCP/TLS: невозможно применить настройки");}
struct Runtime{Runtime(){if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("TCP/TLS: libcurl не инициализирован");}~Runtime(){curl_global_cleanup();}};
int progress(void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<std::stop_token*>(p)->stop_requested()?1:0;}
void delay(Clock::time_point deadline,std::stop_token stop){
    ensure(stop);
    auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now());
    if(remaining.count()>0)std::this_thread::sleep_for(std::min(remaining,std::chrono::milliseconds(20)));
}
}
struct RawStreamScopeLease::Impl {
    std::optional<LanScope> scope;std::string source,peer,scope_digest,route_digest;unsigned short port=0;unsigned index=0;
    std::function<bool()> owner;std::atomic_bool invalid=false;mutable std::recursive_mutex socket_mutex;std::mutex observation_mutex;SOCKET active=INVALID_SOCKET;bool used=false,handed=false,prereq_seen=false;
    std::optional<RawStreamReceipt> observed;Clock::time_point last{};
    Impl(std::optional<LanScope> s,std::string local,std::string target,unsigned short p,unsigned i,std::string sd,std::string rd,std::function<bool()> valid):scope(std::move(s)),source(std::move(local)),peer(std::move(target)),scope_digest(std::move(sd)),route_digest(std::move(rd)),port(p),index(i),owner(std::move(valid)){}
    void revoke()noexcept{invalid.store(true);std::lock_guard lock(socket_mutex);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);}
    bool current(bool exact=false)noexcept{
        try{
            if(invalid.load()||!owner||!owner())throw std::runtime_error("TCP/TLS: локальный контекст отозван");
            std::lock_guard observation_lock(observation_mutex);
            const auto now=Clock::now();
            if(scope&&(exact||last==Clock::time_point{}||now-last>=std::chrono::milliseconds(500))){
                last=now;const auto state=observe_network_scope();
                if(!state.owns_exact_scope(*scope)||std::count_if(state.scopes.begin(),state.scopes.end(),[&](const auto& current){return current.hardware&&lan_scope_receipt_key(current)==lan_scope_receipt_key(*scope);})!=1||!state.has_local_socket_source(source)||state.scope_digest(*scope)!=scope_digest||state.route_digest!=route_digest||!lan_guided_target(*scope,peer)||!lan_endpoint_onlink(*scope,peer))throw std::runtime_error("TCP/TLS: локальный контекст отозван");
            }
            if(invalid.load()||!owner())throw std::runtime_error("TCP/TLS: локальный контекст отозван");return true;
        }catch(...){revoke();return false;}
    }
    void require(bool exact=false){if(!current(exact))throw std::runtime_error("TCP/TLS: локальный контекст отозван");}
    void locked_owner(){
        bool ok=false;try{ok=!invalid.load()&&owner&&owner();}catch(...){}
        if(!ok){invalid.store(true);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);throw std::runtime_error("TCP/TLS: локальный контекст отозван");}
    }
    void claim(){std::lock_guard lock(socket_mutex);if(invalid.load()||used)throw std::runtime_error("TCP/TLS: локальный контекст отозван или уже использован");used=true;}
    void attach(SOCKET s){require(true);std::lock_guard lock(socket_mutex);locked_owner();if(!used||active!=INVALID_SOCKET||s==INVALID_SOCKET)throw std::runtime_error("TCP/TLS: локальный контекст отозван");active=s;}
    void bind_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw std::runtime_error("TCP/TLS: локальный контекст отозван");
        DWORD network_index=htonl(index),actual=0;int len=sizeof(actual);
        if(!index||setsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<const char*>(&network_index),sizeof(network_index))||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("TCP/TLS: выбранный LAN-интерфейс не подтверждён");
        sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(Subnet4::ip(source));
        if(bind(s,reinterpret_cast<const sockaddr*>(&local),sizeof(local)))throw std::runtime_error("TCP/TLS: исходный адрес недоступен");
    }
    int start_connect(SOCKET s,const sockaddr* remote,int len){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw std::runtime_error("TCP/TLS: локальный контекст отозван");return ::connect(s,remote,len);
    }
    void confirm_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw std::runtime_error("TCP/TLS: локальный контекст отозван");
        sockaddr_in local{},remote{};int l=sizeof(local),r=sizeof(remote);DWORD actual=0;int len=sizeof(actual);
        if(getsockname(s,reinterpret_cast<sockaddr*>(&local),&l)||getpeername(s,reinterpret_cast<sockaddr*>(&remote),&r)||local.sin_family!=AF_INET||remote.sin_family!=AF_INET||l!=sizeof(local)||r!=sizeof(remote)||!local.sin_port||ntohs(remote.sin_port)!=port||Subnet4::text(ntohl(local.sin_addr.s_addr))!=source||Subnet4::text(ntohl(remote.sin_addr.s_addr))!=peer||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("TCP/TLS: точная локальная конечная точка не подтверждена");
        observed=RawStreamReceipt{source,peer,port,ntohs(local.sin_port),index};
    }
    template<class F>auto io(SOCKET s,F call){
        require();std::lock_guard lock(socket_mutex);locked_owner();if(active!=s||!observed)throw std::runtime_error("TCP/TLS: локальный контекст отозван");return call();
    }
    void close_exact(SOCKET s)noexcept{
        std::lock_guard lock(socket_mutex);
        if(active!=s||s==INVALID_SOCKET)return;
        invalid.store(true);shutdown(s,SD_BOTH);active=INVALID_SOCKET;closesocket(s);
    }
    void close_remaining()noexcept{
        std::lock_guard lock(socket_mutex);close_exact(active);
    }
    static curl_socket_t open_socket(void* p,curlsocktype purpose,struct curl_sockaddr* address)noexcept{
        auto& self=*static_cast<Impl*>(p);
        try{
            std::lock_guard lock(self.socket_mutex);self.locked_owner();
            if(purpose!=CURLSOCKTYPE_IPCXN||!address||address->family!=AF_INET||address->socktype!=SOCK_STREAM||address->protocol!=IPPROTO_TCP||address->addrlen!=sizeof(sockaddr_in)||self.handed||self.active==INVALID_SOCKET||!self.observed)throw std::runtime_error("TCP/TLS: неверный сокет curl");
            auto* remote=reinterpret_cast<const sockaddr_in*>(&address->addr);
            if(remote->sin_family!=AF_INET||ntohs(remote->sin_port)!=self.port||Subnet4::text(ntohl(remote->sin_addr.s_addr))!=self.peer)throw std::runtime_error("TCP/TLS: неверный адрес curl");
            self.handed=true;return self.active;
        }catch(...){self.revoke();return CURL_SOCKET_BAD;}
    }
    static int socket_option(void* p,curl_socket_t s,curlsocktype purpose)noexcept{
        auto& self=*static_cast<Impl*>(p);
        try{std::lock_guard lock(self.socket_mutex);self.locked_owner();if(purpose!=CURLSOCKTYPE_IPCXN||s!=self.active||!self.handed||!self.observed)throw std::runtime_error("TCP/TLS: неверный сокет");return CURL_SOCKOPT_ALREADY_CONNECTED;}
        catch(...){self.revoke();return CURL_SOCKOPT_ERROR;}
    }
    static int close_socket(void* p,curl_socket_t s)noexcept{static_cast<Impl*>(p)->close_exact(s);return 0;}
    static int prereq(void* p,char* remote,char* local,int remote_port,int local_port)noexcept{
        auto& self=*static_cast<Impl*>(p);
        try{std::lock_guard lock(self.socket_mutex);self.locked_owner();
            if(!remote||!local||!self.observed||!self.handed||self.active==INVALID_SOCKET||self.peer!=remote||self.source!=local||remote_port!=self.port||local_port!=self.observed->source_port)throw std::runtime_error("TCP/TLS: неверная конечная точка curl");
            self.prereq_seen=true;return CURL_PREREQFUNC_OK;
        }catch(...){self.revoke();return CURL_PREREQFUNC_ABORT;}
    }
    static int progress(void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t)noexcept{return static_cast<Impl*>(p)->invalid.load()?1:0;}
};
RawStreamScopeLease::RawStreamScopeLease(std::unique_ptr<Impl> p):impl_(std::move(p)){}
RawStreamScopeLease::~RawStreamScopeLease(){revoke();}
void RawStreamScopeLease::revoke()noexcept{if(impl_)impl_->revoke();}
bool RawStreamScopeLease::revoked()const noexcept{return !impl_||impl_->invalid.load();}
bool RawStreamScopeLease::matches_endpoint(std::string_view peer,unsigned short port)const noexcept{return impl_&&impl_->peer==peer&&impl_->port==port;}
std::optional<RawStreamReceipt> RawStreamScopeLease::receipt()const{if(!impl_)return {};std::lock_guard lock(impl_->socket_mutex);return impl_->observed;}
std::shared_ptr<RawStreamScopeLease> RawStreamScopeLease::for_lan(const LanScope& scope,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner){
    if(!port||!owner||network_receipt_material(scope_digest,"raw-stream",1,1).empty()||network_receipt_material(route_digest,"raw-stream",1,1).empty()||!scope.interface_index||!lan_guided_target(scope,peer)||Subnet4::text(Subnet4::ip(peer))!=peer)throw std::invalid_argument("TCP/TLS: точный локальный адрес или владелец не подтверждён");
    return std::shared_ptr<RawStreamScopeLease>(new RawStreamScopeLease(std::make_unique<Impl>(scope,scope.source,std::move(peer),port,scope.interface_index,std::move(scope_digest),std::move(route_digest),std::move(owner))));
}
std::shared_ptr<RawStreamScopeLease> RawStreamScopeLease::loopback_fixture(unsigned short port,std::function<bool()> owner){
    if(port<1024||!owner)throw std::invalid_argument("TCP/TLS: неверная fixture конечная точка");
    SOCKADDR_INET source{},target{},selected{};source.Ipv4.sin_family=target.Ipv4.sin_family=AF_INET;source.Ipv4.sin_addr.s_addr=target.Ipv4.sin_addr.s_addr=htonl(0x7f000001u);MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,0,&source,&target,0,&route,&selected)!=NO_ERROR||!route.InterfaceIndex||selected.si_family!=AF_INET||selected.Ipv4.sin_addr.s_addr!=source.Ipv4.sin_addr.s_addr)throw std::runtime_error("TCP/TLS: loopback fixture маршрут отсутствует");
    MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=route.InterfaceIndex;if(GetIfEntry2(&adapter)!=NO_ERROR||adapter.Type!=IF_TYPE_SOFTWARE_LOOPBACK)throw std::runtime_error("TCP/TLS: fixture не на loopback");
    return std::shared_ptr<RawStreamScopeLease>(new RawStreamScopeLease(std::make_unique<Impl>(std::nullopt,"127.0.0.1","127.0.0.1",port,route.InterfaceIndex,"","",std::move(owner))));
}
struct RawStream::Impl{
    CURL* handle=nullptr;
    std::shared_ptr<RawStreamScopeLease> scope;
    std::unique_ptr<std::stop_callback<std::function<void()>>> stopped;
    std::jthread monitor;
    SOCKET socket=INVALID_SOCKET;
    Impl(){static Runtime runtime;handle=curl_easy_init();if(!handle)throw std::runtime_error("TCP/TLS: не удалось создать соединение");}
    ~Impl(){
        // Shutdown before curl cleanup: Schannel may attempt close_notify.
        // Curl is worker-only; the monitor never calls any curl function.
        if(scope){scope->revoke();monitor.request_stop();}
        curl_easy_cleanup(handle);
        if(scope){scope->impl_->close_remaining();if(monitor.joinable())monitor.join();}
    }
    void scoped_connect(std::shared_ptr<RawStreamScopeLease> lease,bool tls,std::stop_token stop){
        if(!lease||!stop.stop_possible())throw std::invalid_argument("TCP/TLS: отсутствует локальный контекст или отмена");
        // Claim before installing the callback: a pre-requested stop must
        // consume and revoke this new lease, but a duplicate (including a
        // pre-requested duplicate) must never touch a different active owner.
        lease->impl_->claim();scope=std::move(lease);
        auto& owned=*scope->impl_;
        stopped=std::make_unique<std::stop_callback<std::function<void()>>>(stop,[lease=scope]{lease->revoke();});
        owned.require(true);
        monitor=std::jthread([lease=scope](std::stop_token token){
            while(!token.stop_requested()&&lease->impl_->current())std::this_thread::sleep_for(std::chrono::milliseconds(50));
        });
        // curl_global_init already initialized Winsock. The socket remains
        // ours until handed exactly once to curl; all close paths share the
        // exact registered handle and never close a recycled numeric handle.
        socket=::socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        if(socket==INVALID_SOCKET)throw std::runtime_error("TCP/TLS: сокет не создан");
        try{owned.attach(socket);}catch(...){closesocket(socket);socket=INVALID_SOCKET;throw;}
        u_long nonblocking=1;if(ioctlsocket(socket,FIONBIO,&nonblocking))throw std::runtime_error("TCP/TLS: неблокирующий сокет недоступен");
        owned.bind_socket(socket);
        sockaddr_in remote{};remote.sin_family=AF_INET;remote.sin_addr.s_addr=htonl(Subnet4::ip(owned.peer));remote.sin_port=htons(owned.port);
        if(owned.start_connect(socket,reinterpret_cast<const sockaddr*>(&remote),sizeof(remote))==SOCKET_ERROR){
            if(WSAGetLastError()!=WSAEWOULDBLOCK)throw std::runtime_error("TCP/TLS: подключение отклонено");
            auto deadline=Clock::now()+std::chrono::seconds(6);
            for(;;){
                owned.require();if(Clock::now()>=deadline)throw std::runtime_error("TCP/TLS: тайм-аут");
                fd_set ready{},err{};FD_ZERO(&ready);FD_ZERO(&err);FD_SET(socket,&ready);FD_SET(socket,&err);timeval wait{0,50000};
                auto n=select(0,nullptr,&ready,&err,&wait);owned.require();
                if(n<0||FD_ISSET(socket,&err))throw std::runtime_error("TCP/TLS: подключение отклонено");
                if(n>0&&FD_ISSET(socket,&ready)){int code=0,size=sizeof(code);if(getsockopt(socket,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&code),&size)||code)throw std::runtime_error("TCP/TLS: подключение не подтверждено");break;}
            }
        }
        // Exact actual TCP endpoint and interface BEFORE any curl/TLS bytes.
        owned.confirm_socket(socket);
        auto p=handle;auto origin=std::string(tls?"https://":"http://")+owned.peer+":"+std::to_string(owned.port)+"/";
        option(p,CURLOPT_URL,origin.c_str());option(p,CURLOPT_PROTOCOLS_STR,tls?"https":"http");
        option(p,CURLOPT_PROXY,"");option(p,CURLOPT_NOPROXY,"*");option(p,CURLOPT_FOLLOWLOCATION,0L);
        option(p,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));option(p,CURLOPT_IPRESOLVE,static_cast<long>(CURL_IPRESOLVE_V4));
        option(p,CURLOPT_CONNECT_ONLY,1L);option(p,CURLOPT_FRESH_CONNECT,1L);option(p,CURLOPT_SSL_SESSIONID_CACHE,0L);
        option(p,CURLOPT_CONNECTTIMEOUT_MS,6000L);option(p,CURLOPT_TIMEOUT_MS,8000L);option(p,CURLOPT_NOSIGNAL,1L);
        option(p,CURLOPT_SSL_ENABLE_ALPN,0L);option(p,CURLOPT_HTTP_VERSION,static_cast<long>(CURL_HTTP_VERSION_1_1));
        if(tls){option(p,CURLOPT_SSL_VERIFYPEER,1L);option(p,CURLOPT_SSL_VERIFYHOST,2L);option(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));}
        option(p,CURLOPT_OPENSOCKETFUNCTION,RawStreamScopeLease::Impl::open_socket);option(p,CURLOPT_OPENSOCKETDATA,&owned);
        option(p,CURLOPT_SOCKOPTFUNCTION,RawStreamScopeLease::Impl::socket_option);option(p,CURLOPT_SOCKOPTDATA,&owned);
        option(p,CURLOPT_CLOSESOCKETFUNCTION,RawStreamScopeLease::Impl::close_socket);option(p,CURLOPT_CLOSESOCKETDATA,&owned);
        option(p,CURLOPT_PREREQFUNCTION,RawStreamScopeLease::Impl::prereq);option(p,CURLOPT_PREREQDATA,&owned);
        option(p,CURLOPT_XFERINFOFUNCTION,RawStreamScopeLease::Impl::progress);option(p,CURLOPT_XFERINFODATA,&owned);option(p,CURLOPT_NOPROGRESS,0L);
        auto rc=curl_easy_perform(p);owned.require(true);
        if(rc!=CURLE_OK)throw std::runtime_error("TCP/TLS: scoped connect не подтверждён ("+std::to_string(rc)+")");
        curl_socket_t actual=CURL_SOCKET_BAD;
        if(!owned.prereq_seen||curl_easy_getinfo(p,CURLINFO_ACTIVESOCKET,&actual)!=CURLE_OK||actual!=socket)throw std::runtime_error("TCP/TLS: активный сокет не подтверждён");
        // Prerequisite runs AFTER TLS. No app data until this final proof.
        owned.confirm_socket(socket);option(p,CURLOPT_NOPROGRESS,1L);
    }
    void require(std::stop_token stop){if(stop.stop_requested()){if(scope)scope->revoke();ensure(stop);}if(scope)scope->impl_->require();}
    template<class F>auto io(F call){return scope?scope->impl_->io(socket,call):call();}
};
RawStream::RawStream(std::string host,unsigned short port,bool tls,std::stop_token stop):impl_(std::make_unique<Impl>()){
    ensure(stop);if(host.empty()||host.size()>253||!port||host.find_first_of("/?#@ \\%\t\r\n")!=std::string::npos)throw std::invalid_argument("TCP/TLS: укажите сервер и порт");
    auto url=Url::parse("https://"+host+":"+std::to_string(port)+"/");
    auto dns_host=url.host;while(!dns_host.empty()&&dns_host.back()=='.')dns_host.pop_back();
    if(dns_host=="onion"||dns_host=="i2p"||dns_host.ends_with(".onion")||dns_host.ends_with(".i2p"))throw std::invalid_argument("TCP/TLS: адрес скрытой сети нельзя отправлять в системный DNS");
    if(!tls){auto ip=Subnet4::ip(url.host);if(Subnet4::text(ip)!=url.host||((ip>>24)!=127&&!private_lan_ipv4(ip)))throw std::invalid_argument("TCP без TLS: только частный IPv4/loopback");}
    auto h=url.host.find(':')==std::string::npos?url.host:"["+url.host+"]";
    auto origin=std::string(tls?"https://":"http://")+h+":"+std::to_string(port)+"/";
    auto p=impl_->handle;option(p,CURLOPT_URL,origin.c_str());option(p,CURLOPT_PROTOCOLS_STR,tls?"https":"http");
    option(p,CURLOPT_PROXY,"");option(p,CURLOPT_NOPROXY,"*");option(p,CURLOPT_FOLLOWLOCATION,0L);
    option(p,CURLOPT_CONNECT_ONLY,1L);option(p,CURLOPT_CONNECTTIMEOUT_MS,6000L);option(p,CURLOPT_TIMEOUT_MS,8000L);
    option(p,CURLOPT_NOSIGNAL,1L);option(p,CURLOPT_SSL_ENABLE_ALPN,0L);option(p,CURLOPT_HTTP_VERSION,static_cast<long>(CURL_HTTP_VERSION_1_1));
    if(tls){option(p,CURLOPT_SSL_VERIFYPEER,1L);option(p,CURLOPT_SSL_VERIFYHOST,2L);option(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));}
    option(p,CURLOPT_XFERINFOFUNCTION,progress);option(p,CURLOPT_XFERINFODATA,&stop);option(p,CURLOPT_NOPROGRESS,0L);
    const auto rc=curl_easy_perform(p);ensure(stop);option(p,CURLOPT_NOPROGRESS,1L);option(p,CURLOPT_XFERINFODATA,static_cast<void*>(nullptr));
    if(rc==CURLE_PEER_FAILED_VERIFICATION||rc==CURLE_SSL_CONNECT_ERROR||rc==CURLE_SSL_CACERT_BADFILE)throw std::runtime_error("TCP/TLS: сертификат или TLS не подтверждён");
    if(rc!=CURLE_OK)throw std::runtime_error("TCP/TLS: соединение не установлено ("+std::to_string(rc)+")");
}
RawStream::RawStream(std::shared_ptr<RawStreamScopeLease> lease,bool tls,std::stop_token stop):impl_(std::make_unique<Impl>()){impl_->scoped_connect(std::move(lease),tls,stop);}
RawStream::~RawStream()=default;
bool RawStream::scoped_current()const noexcept{return impl_&&impl_->scope&&impl_->scope->impl_->current();}
void RawStream::send(std::span<const std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout){
    struct Fail{std::shared_ptr<RawStreamScopeLease> scope;bool success=false;~Fail(){if(scope&&!success)scope->revoke();}} fail{impl_->scope};
    std::stop_callback stopped(stop,[scope=impl_->scope]{if(scope)scope->revoke();});
    auto deadline=Clock::now()+timeout;while(!data.empty()){impl_->require(stop);if(Clock::now()>=deadline)throw std::runtime_error("TCP/TLS: истекло время отправки");
        std::size_t n=0;auto rc=impl_->io([&]{return curl_easy_send(impl_->handle,data.data(),data.size(),&n);});
        if(impl_->scope)impl_->require(stop);
        if(rc==CURLE_AGAIN){delay(deadline,stop);continue;}if(rc!=CURLE_OK||!n||n>data.size())throw std::runtime_error("TCP/TLS: отправка не завершена");
        data=data.subspan(n);
    }
    fail.success=true;
}
std::size_t RawStream::receive(std::span<std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout){
    if(data.empty())return 0;struct Fail{std::shared_ptr<RawStreamScopeLease> scope;bool success=false;~Fail(){if(scope&&!success)scope->revoke();}} fail{impl_->scope};std::stop_callback stopped(stop,[scope=impl_->scope]{if(scope)scope->revoke();});auto deadline=Clock::now()+timeout;
    do{std::size_t n=0;
        // On refusal wipe the caller buffer before propagating; only
        // release bytes after exact currentness is checked after curl.
        struct Guard{std::span<std::uint8_t> bytes;bool wipe;~Guard(){if(wipe&&!bytes.empty())SecureZeroMemory(bytes.data(),bytes.size());}} guard{data,bool(impl_->scope)};
        impl_->require(stop);auto rc=impl_->io([&]{return curl_easy_recv(impl_->handle,data.data(),data.size(),&n);});
        if(impl_->scope)impl_->require(stop);
        if(rc==CURLE_OK){if(!n||n>data.size())throw std::runtime_error("TCP/TLS: соединение закрыто");guard.wipe=false;fail.success=true;return n;}
        if(rc!=CURLE_AGAIN)throw std::runtime_error("TCP/TLS: ошибка чтения");delay(deadline,stop);
    }while(Clock::now()<deadline);if(impl_->scope)impl_->require(stop);fail.success=true;return 0;
}
}
