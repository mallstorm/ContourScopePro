#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <cerrno>
#include <climits>
#include <mutex>
#include <type_traits>
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include <bcrypt.h>
#include <libssh2.h>
#include <libssh2_sftp.h>
#include "contour/ssh_win.hpp"
#include "contour/domain.hpp"
#include "contour/platform.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <random>
#include <set>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
constexpr std::uint64_t file_limit=256ull*1024*1024;
struct Abort:std::runtime_error{using std::runtime_error::runtime_error;};
struct Refused:std::runtime_error{using std::runtime_error::runtime_error;};
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw Abort("Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Socket{SOCKET h=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);~Socket(){if(h!=INVALID_SOCKET)closesocket(h);}};
struct Library{Library(){if(libssh2_init(0))throw Abort("libssh2 initialization");}~Library(){libssh2_exit();}};
void init_library(){static Library runtime;}
void wipe(std::string& value){if(!value.empty())SecureZeroMemory(value.data(),value.size());}
template<class T>struct Wipe{T& value;~Wipe(){if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(typename T::value_type));}};
struct Deadline{
    std::stop_token stop;Clock::time_point until;std::function<void()> guard;
    void check()const{if(stop.stop_requested())throw Abort("Отменено");if(Clock::now()>=until)throw Abort("SSH/SFTP: время операции истекло");if(guard)guard();}
};
Deadline deadline(std::stop_token s,int seconds){return{s,Clock::now()+std::chrono::seconds(seconds),{}};}
void socket_wait(SOCKET socket,bool read,bool write,const Deadline& d){
    for(;;){
        d.check();fd_set rd{},wr{},err{};FD_ZERO(&rd);FD_ZERO(&wr);FD_ZERO(&err);
        if(read)FD_SET(socket,&rd);if(write)FD_SET(socket,&wr);FD_SET(socket,&err);
        if(!read&&!write){std::this_thread::sleep_for(std::chrono::milliseconds(20));return;}
        timeval tv{0,100000};auto n=select(0,read?&rd:nullptr,write?&wr:nullptr,&err,&tv);
        if(n<0||FD_ISSET(socket,&err))throw Abort("SSH: TCP соединение прервано");
        if(n>0)return;
    }
}
std::uint32_t address(const std::string& host){
    auto ip=Subnet4::ip(host);if(!ip||ip==0xffffffffu||(ip>>24)>=224)throw std::invalid_argument("SSH: укажите конкретный IPv4 сервера");
    return ip;
}
void connect_socket(SOCKET s,std::uint32_t ip,unsigned short port,const Deadline& d,std::function<int(const sockaddr*,int)> start={}){
    if(s==INVALID_SOCKET||!port)throw Abort("SSH: неверный сокет/порт");
    u_long nonblocking=1;if(ioctlsocket(s,FIONBIO,&nonblocking))throw Abort("SSH: nonblocking socket");
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(ip);a.sin_port=htons(port);
    if((start?start(reinterpret_cast<const sockaddr*>(&a),sizeof(a)) : ::connect(s,reinterpret_cast<const sockaddr*>(&a),sizeof(a)))==SOCKET_ERROR){
        if(WSAGetLastError()!=WSAEWOULDBLOCK)throw Abort("SSH TCP подключение отклонено");
        socket_wait(s,false,true,d);int error=0,len=sizeof error;if(getsockopt(s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&len)||error)throw Abort("SSH TCP подключение не подтверждено");
    }
}
struct LocalHandle{HANDLE h=INVALID_HANDLE_VALUE;~LocalHandle(){close();}void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}};
std::uint64_t regular_local(LocalHandle& file,const std::filesystem::path& path,std::uint64_t limit){
    file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(file.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось открыть выбранный файл");
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER bytes{};
    if(GetFileType(file.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!GetFileSizeEx(file.h,&bytes)||bytes.QuadPart<0||std::uint64_t(bytes.QuadPart)>limit)throw std::runtime_error("Файл не обычный или превышает допустимый размер");
    return static_cast<std::uint64_t>(bytes.QuadPart);
}
class LocalDownload{
    std::filesystem::path target_,temp_;LocalHandle file_;
public:
    explicit LocalDownload(std::filesystem::path target):target_(std::move(target)){
        if(target_.empty()||std::filesystem::exists(target_))throw Refused("Выберите новый файл, перезапись запрещена");
        std::random_device random;
        for(unsigned i=0;i<8;++i){temp_=target_;temp_+=L".sftp-part-"+std::to_wstring(random());file_.h=CreateFileW(temp_.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file_.h!=INVALID_HANDLE_VALUE)return;if(GetLastError()!=ERROR_ALREADY_EXISTS&&GetLastError()!=ERROR_FILE_EXISTS)break;}
        temp_.clear();throw std::runtime_error("Не удалось создать частичный файл");
    }
    ~LocalDownload(){file_.close();if(!temp_.empty())DeleteFileW(temp_.c_str());}
    void write(const char* data,DWORD size){DWORD count=0;if(!WriteFile(file_.h,data,size,&count,nullptr)||count!=size)throw std::runtime_error("Не удалось записать файл");}
    void finish(){if(!FlushFileBuffers(file_.h))throw std::runtime_error("Не удалось записать файл на диск");file_.close();if(!MoveFileExW(temp_.c_str(),target_.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Путь занят или недоступен; перезапись запрещена");temp_.clear();}
};
}
SshAuth::~SshAuth(){wipe(user);wipe(secret);}
struct SshScopeLease::Impl {
    std::optional<LanScope> scope;std::string source,peer,scope_digest,route_digest;unsigned short port=0;unsigned index=0;
    std::function<bool()> owner;std::atomic_bool invalid=false;mutable std::mutex socket_mutex;SOCKET active=INVALID_SOCKET;bool used=false;
    std::optional<SshScopedReceipt> observed;Clock::time_point last{};
    Impl(std::optional<LanScope> s,std::string local,std::string target,unsigned short p,unsigned i,std::string sd,std::string rd,std::function<bool()> valid):scope(std::move(s)),source(std::move(local)),peer(std::move(target)),scope_digest(std::move(sd)),route_digest(std::move(rd)),port(p),index(i),owner(std::move(valid)){}
    void revoke()noexcept{
        invalid.store(true);std::lock_guard lock(socket_mutex);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);
    }
    bool current(bool exact=false)noexcept{
        try{
            if(invalid.load()||!owner||!owner())throw Abort("owner");
            const auto now=Clock::now();
            if(scope&&(exact||last==Clock::time_point{}||now-last>=std::chrono::milliseconds(500))){
                last=now;const auto state=observe_network_scope();
                if(!state.owns_exact_scope(*scope)||std::count_if(state.scopes.begin(),state.scopes.end(),[&](const auto& current){return current.hardware&&lan_scope_receipt_key(current)==lan_scope_receipt_key(*scope);})!=1||!state.has_local_socket_source(source)||state.scope_digest(*scope)!=scope_digest||state.route_digest!=route_digest||!lan_guided_target(*scope,peer)||!lan_endpoint_onlink(*scope,peer))throw Abort("scope");
            }
            if(invalid.load()||!owner())throw Abort("owner");return true;
        }catch(...){revoke();return false;}
    }
    void require(bool exact=false){if(!current(exact))throw Abort("SSH: локальная сеть или владелец сеанса изменились");}
    void claim(){
        std::lock_guard lock(socket_mutex);if(invalid.load()||used)throw Abort("SSH: локальный сеанс недоступен или уже использован");used=true;
    }
    void attach(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);if(invalid.load()||!used||active!=INVALID_SOCKET||s==INVALID_SOCKET)throw Abort("SSH: локальный сокет недоступен");active=s;
    }
    void detach(SOCKET s)noexcept{std::lock_guard lock(socket_mutex);if(active==s)active=INVALID_SOCKET;}
    void bind_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);if(invalid.load()||active!=s)throw Abort("SSH: локальный сеанс отозван");
        DWORD network_index=htonl(index),actual=0;int len=sizeof(actual);
        if(!index||setsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<const char*>(&network_index),sizeof(network_index))||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw Abort("SSH: выбранный LAN-интерфейс не подтверждён");
        sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(address(source));
        if(bind(s,reinterpret_cast<const sockaddr*>(&local),sizeof(local)))throw Abort("SSH: исходный адрес недоступен");
    }
    int start_connect(SOCKET s,const sockaddr* remote,int len){
        require(true);std::lock_guard lock(socket_mutex);if(invalid.load()||active!=s)throw Abort("SSH: локальный сеанс отозван");
        return ::connect(s,remote,len);
    }
    void confirm_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);if(invalid.load()||active!=s)throw Abort("SSH: локальный сеанс отозван");
        sockaddr_in local{},remote{};int l=sizeof(local),r=sizeof(remote);DWORD actual=0;int len=sizeof(actual);
        if(getsockname(s,reinterpret_cast<sockaddr*>(&local),&l)||getpeername(s,reinterpret_cast<sockaddr*>(&remote),&r)||local.sin_family!=AF_INET||remote.sin_family!=AF_INET||l!=sizeof(local)||r!=sizeof(remote)||!local.sin_port||ntohs(remote.sin_port)!=port||Subnet4::text(ntohl(local.sin_addr.s_addr))!=source||Subnet4::text(ntohl(remote.sin_addr.s_addr))!=peer||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw Abort("SSH: точная локальная конечная точка не подтверждена");
        observed=SshScopedReceipt{source,peer,port,ntohs(local.sin_port),index};
    }
    template<class F>ssize_t io(SOCKET s,F call)noexcept{
        try{if(!current())return -EIO;std::lock_guard lock(socket_mutex);if(invalid.load()||active!=s)return -EIO;return call();}catch(...){revoke();return -EIO;}
    }
};
SshScopeLease::SshScopeLease(std::unique_ptr<Impl> p):impl_(std::move(p)){}
SshScopeLease::~SshScopeLease(){revoke();}
void SshScopeLease::revoke()noexcept{if(impl_)impl_->revoke();}
bool SshScopeLease::revoked()const noexcept{return !impl_||impl_->invalid.load();}
std::optional<SshScopedReceipt> SshScopeLease::receipt()const{if(!impl_)return {};std::lock_guard lock(impl_->socket_mutex);return impl_->observed;}
std::shared_ptr<SshScopeLease> SshScopeLease::for_lan(const LanScope& scope,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner){
    if(!port||!owner||network_receipt_material(scope_digest,"ssh",1,1).empty()||network_receipt_material(route_digest,"ssh",1,1).empty()||!scope.interface_index||!lan_guided_target(scope,peer)||Subnet4::text(address(peer))!=peer)throw Abort("SSH: точный локальный адрес или владелец не подтверждён");
    return std::shared_ptr<SshScopeLease>(new SshScopeLease(std::make_unique<Impl>(scope,scope.source,std::move(peer),port,scope.interface_index,std::move(scope_digest),std::move(route_digest),std::move(owner))));
}
std::shared_ptr<SshScopeLease> SshScopeLease::loopback_fixture(unsigned short port,std::function<bool()> owner){
    if(port<1024||!owner)throw Abort("SSH: неверная fixture конечная точка");
    SOCKADDR_INET source{},target{},selected{};source.Ipv4.sin_family=target.Ipv4.sin_family=AF_INET;source.Ipv4.sin_addr.s_addr=target.Ipv4.sin_addr.s_addr=htonl(0x7f000001u);MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,0,&source,&target,0,&route,&selected)!=NO_ERROR||!route.InterfaceIndex||selected.si_family!=AF_INET||selected.Ipv4.sin_addr.s_addr!=source.Ipv4.sin_addr.s_addr)throw Abort("SSH: loopback fixture маршрут отсутствует");
    MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=route.InterfaceIndex;if(GetIfEntry2(&adapter)!=NO_ERROR||adapter.Type!=IF_TYPE_SOFTWARE_LOOPBACK)throw Abort("SSH: fixture не на loopback");
    return std::shared_ptr<SshScopeLease>(new SshScopeLease(std::make_unique<Impl>(std::nullopt,"127.0.0.1","127.0.0.1",port,route.InterfaceIndex,"","",std::move(owner))));
}
struct SshClient::Impl{
    Wsa wsa;Socket socket;LIBSSH2_SESSION* session=nullptr;LIBSSH2_SFTP* sftp=nullptr;
    std::atomic<bool> usable=false;SshHostKey observed;std::string root;std::shared_ptr<SshScopeLease> scope_lease;std::mutex operation_mutex;
    using SendCallback=ssize_t (*)(libssh2_socket_t,const void*,size_t,int,void**);
    using RecvCallback=ssize_t (*)(libssh2_socket_t,void*,size_t,int,void**);
    SendCallback original_send=nullptr;RecvCallback original_recv=nullptr;
    std::array<std::uint8_t,32> approved_hostkey{};bool hostkey_latched=false;
    explicit Impl(std::shared_ptr<SshScopeLease> lease={}):scope_lease(std::move(lease)){init_library();}
    // Called only on the owning serialized libssh2 worker. The pinned libssh2
    // accessor is a direct read of session->server_hostkey_sha256[_valid],
    // not a reentrant transport operation. Rekey replaces these bytes.
    bool current_approved_hostkey()noexcept{
        if(!hostkey_latched)return true;
        if(!scope_lease||scope_lease->revoked())return false;
        auto raw=libssh2_hostkey_hash(session,LIBSSH2_HOSTKEY_HASH_SHA256);
        const auto current=raw?std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(raw),32):std::span<const std::uint8_t>{};
        if(ssh_scoped_hash_matches(approved_hostkey,current))return true;
        scope_lease->revoke();usable=false;return false;
    }
    void require_approved_hostkey(){if(!current_approved_hostkey())throw Abort("SSH: подтверждённый ключ сеанса изменился или недоступен");}
    void latch_approved_hostkey(const std::string& pin){
        auto raw=libssh2_hostkey_hash(session,LIBSSH2_HOSTKEY_HASH_SHA256);
        if(!scope_lease||hostkey_latched||!raw||!ssh_pin_matches(pin,ssh_fingerprint({reinterpret_cast<const std::uint8_t*>(raw),32})))throw Abort("SSH: точный ключ сеанса не подтверждён");
        std::copy_n(reinterpret_cast<const std::uint8_t*>(raw),approved_hostkey.size(),approved_hostkey.begin());hostkey_latched=true;require_approved_hostkey();
    }
    static LIBSSH2_SEND_FUNC(scoped_send){
        auto* p=abstract?static_cast<Impl*>(*abstract):nullptr;if(!p||!p->scope_lease||!p->original_send||length>INT_MAX||p->scope_lease->revoked()||!p->current_approved_hostkey())return -EIO;
        return p->scope_lease->impl_->io(socket,[&]{return p->original_send(socket,buffer,length,flags,abstract);});
    }
    static LIBSSH2_RECV_FUNC(scoped_recv){
        auto* p=abstract?static_cast<Impl*>(*abstract):nullptr;if(!p||!p->scope_lease||!p->original_recv||length>INT_MAX||p->scope_lease->revoked()||!p->current_approved_hostkey())return -EIO;
        return p->scope_lease->impl_->io(socket,[&]{return p->original_recv(socket,buffer,length,flags,abstract);});
    }
    Deadline make_deadline(std::stop_token stop,int seconds){auto d=deadline(stop,seconds);if(scope_lease)d.guard=[this]{scope_lease->impl_->require();require_approved_hostkey();};return d;}
    void scoped_abort()noexcept{if(scope_lease)scope_lease->revoke();usable=false;if(socket.h!=INVALID_SOCKET)shutdown(socket.h,SD_BOTH);}

    ~Impl(){
        if(scope_lease)scope_lease->revoke(); // close the wire first; scoped callbacks reject all subsequent IO
        if(session){
            libssh2_session_set_blocking(session,1);libssh2_session_set_timeout(session,500);
            if(sftp){libssh2_sftp_shutdown(sftp);sftp=nullptr;}
            if(!scope_lease)libssh2_session_disconnect_ex(session,SSH_DISCONNECT_BY_APPLICATION,"ContourScope closed session","");
            if(socket.h!=INVALID_SOCKET)shutdown(socket.h,SD_BOTH);
            libssh2_session_free(session);session=nullptr;
        }
        if(scope_lease)scope_lease->impl_->detach(socket.h);
    }
    void wait(const Deadline& d){
        auto directions=libssh2_session_block_directions(session);
        socket_wait(socket.h,(directions&LIBSSH2_SESSION_BLOCK_INBOUND)!=0,(directions&LIBSSH2_SESSION_BLOCK_OUTBOUND)!=0,d);
    }
    template<typename F>auto retry(F f,const Deadline& d){
        for(;;){d.check();auto result=f();if(result!=LIBSSH2_ERROR_EAGAIN)return result;wait(d);}
    }
    template<typename F>auto retry_ptr(F f,const Deadline& d,const char* why){
        for(;;){d.check();auto result=f();if(result)return result;if(libssh2_session_last_errno(session)!=LIBSSH2_ERROR_EAGAIN)throw std::runtime_error(why);wait(d);}
    }
    template<typename F>auto operation(std::stop_token stop,F f){
        if(!usable.load()||(scope_lease&&scope_lease->revoked()))throw Abort("SSH: сеанс закрыт, подключитесь снова");
        std::unique_lock lock(operation_mutex,std::defer_lock);if(scope_lease&&!lock.try_lock())throw Abort("SSH: операция уже выполняется");
        std::stop_callback stopped(stop,[lease=scope_lease]{if(lease)lease->revoke();});
        try{
            if(scope_lease){scope_lease->impl_->require(true);require_approved_hostkey();}
            if constexpr(std::is_void_v<std::invoke_result_t<F>>){f();if(scope_lease){scope_lease->impl_->require(true);require_approved_hostkey();}}
            else{auto result=f();if(scope_lease){scope_lease->impl_->require(true);require_approved_hostkey();}return result;}
        }catch(const Refused&){if(scope_lease&&scope_lease->revoked())scoped_abort();throw;}catch(...){scoped_abort();throw;}
    }
    void handshake(std::string host,unsigned short port,const Deadline& d){
        if(scope_lease){
            auto& owner=*scope_lease->impl_;if(host!=owner.peer||port!=owner.port)throw Abort("SSH: адрес не совпал с локальным разрешением");
            owner.attach(socket.h);owner.bind_socket(socket.h);
            connect_socket(socket.h,address(host),port,d,[&](const sockaddr* a,int n){return owner.start_connect(socket.h,a,n);});
            owner.confirm_socket(socket.h);
            session=libssh2_session_init_ex(nullptr,nullptr,nullptr,this);
        }else{connect_socket(socket.h,address(host),port,d);session=libssh2_session_init();}
        if(!session)throw Abort("SSH: не удалось создать сеанс");
        libssh2_session_set_blocking(session,0);
        if(scope_lease){
            original_send=reinterpret_cast<SendCallback>(libssh2_session_callback_set2(session,LIBSSH2_CALLBACK_SEND,reinterpret_cast<libssh2_cb_generic*>(scoped_send)));
            original_recv=reinterpret_cast<RecvCallback>(libssh2_session_callback_set2(session,LIBSSH2_CALLBACK_RECV,reinterpret_cast<libssh2_cb_generic*>(scoped_recv)));
            if(!original_send||!original_recv)throw Abort("SSH: локальный транспорт не установлен");
        }
        auto pref=[&](int method,const char* list){if(libssh2_session_method_pref(session,method,list)!=0)throw Abort("SSH: современный алгоритм недоступен в WinCNG");};
        pref(LIBSSH2_METHOD_KEX,"ecdh-sha2-nistp256,ecdh-sha2-nistp384,ecdh-sha2-nistp521,diffie-hellman-group14-sha256,diffie-hellman-group16-sha512,diffie-hellman-group18-sha512,diffie-hellman-group-exchange-sha256");
        pref(LIBSSH2_METHOD_HOSTKEY,"ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,rsa-sha2-512,rsa-sha2-256");
        pref(LIBSSH2_METHOD_SIGN_ALGO,"rsa-sha2-512,rsa-sha2-256,ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521");
        for(auto method:{LIBSSH2_METHOD_CRYPT_CS,LIBSSH2_METHOD_CRYPT_SC})pref(method,"aes256-ctr,aes192-ctr,aes128-ctr");
        for(auto method:{LIBSSH2_METHOD_MAC_CS,LIBSSH2_METHOD_MAC_SC})pref(method,"hmac-sha2-256,hmac-sha2-512");
        for(auto method:{LIBSSH2_METHOD_COMP_CS,LIBSSH2_METHOD_COMP_SC})pref(method,"none");
        if(retry([&]{return libssh2_session_handshake(session,socket.h);},d)!=0)throw Abort("SSH: защищённое рукопожатие не подтверждено; проверьте поддержку RSA-SHA2/ECDSA");
        auto bytes=libssh2_hostkey_hash(session,LIBSSH2_HOSTKEY_HASH_SHA256);auto method=libssh2_session_methods(session,LIBSSH2_METHOD_HOSTKEY);
        if(!bytes||!method)throw Abort("SSH: SHA-256 ключ сервера не получен");
        observed={ssh_fingerprint({reinterpret_cast<const std::uint8_t*>(bytes),32}),ssh_display_text(method,120)};if(scope_lease)scope_lease->impl_->confirm_socket(socket.h);
    }
    void authenticate(const std::string& pin,SshAuth& auth,const Deadline& d){
        if(!ssh_pin_matches(pin,observed.fingerprint))throw Abort("SSH: отпечаток ключа не совпал. Учётные данные не отправлены");if(scope_lease){d.check();scope_lease->impl_->confirm_socket(socket.h);}
        if(auth.user.empty()||auth.user.size()>256||auth.secret.size()>4096||auth.secret.find('\0')!=std::string::npos||std::any_of(auth.user.begin(),auth.user.end(),[](unsigned char x){return x<32||x==127;}))throw Abort("SSH: неверный логин или пароль");
        int rc=0;
        if(auth.private_key.empty()){
            if(auth.secret.empty())throw Abort("SSH: введите пароль");
            rc=retry([&]{return libssh2_userauth_password_ex(session,auth.user.data(),static_cast<unsigned>(auth.user.size()),auth.secret.data(),static_cast<unsigned>(auth.secret.size()),nullptr);},d);
        }else{
            LocalHandle file;auto bytes=regular_local(file,auth.private_key,1024*1024);if(!bytes)throw Abort("SSH: пустой ключ");
            std::string key(static_cast<std::size_t>(bytes),'\0');Wipe wipe_key{key};std::size_t pos=0;while(pos<key.size()){d.check();DWORD got=0;if(!ReadFile(file.h,key.data()+pos,static_cast<DWORD>(key.size()-pos),&got,nullptr)||!got)throw Abort("SSH: не удалось прочитать ключ");pos+=got;}
            if(key.find('\0')!=std::string::npos)throw Abort("SSH: нужен текстовый PEM/OpenSSH RSA/ECDSA ключ");
            rc=retry([&]{return libssh2_userauth_publickey_frommemory(session,auth.user.data(),auth.user.size(),nullptr,0,key.data(),key.size(),auth.secret.empty()?nullptr:auth.secret.c_str());},d);
        }
        if(rc!=0||!libssh2_userauth_authenticated(session))throw Abort("SSH: вход отклонён; автоматических повторов и подмены способа нет");
        if(scope_lease){d.check();scope_lease->impl_->confirm_socket(socket.h);}usable=true;
    }
    void ensure_sftp(const Deadline& d){
        if(!sftp)sftp=retry_ptr([&]{return libssh2_sftp_init(session);},d,"SFTP: подсистема недоступна");
    }
    std::string realpath(const std::string& input,const Deadline& d){
        std::array<char,8192> buffer{};
        auto n=retry([&]{return libssh2_sftp_realpath(sftp,input.c_str(),buffer.data(),static_cast<unsigned>(buffer.size()));},d);
        if(n<=0||static_cast<std::size_t>(n)>=buffer.size())throw std::runtime_error("SFTP: не удалось подтвердить канонический путь");
        return ssh_path(std::string_view(buffer.data(),static_cast<std::size_t>(n)));
    }
    LIBSSH2_SFTP_ATTRIBUTES stat(const std::string& path,const Deadline& d){
        LIBSSH2_SFTP_ATTRIBUTES attributes{};auto r=retry([&]{return libssh2_sftp_lstat(sftp,path.c_str(),&attributes);},d);
        if(r!=0)throw std::runtime_error("SFTP: не удалось прочитать атрибуты (код "+std::to_string(libssh2_sftp_last_error(sftp))+")");
        if(!(attributes.flags&LIBSSH2_SFTP_ATTR_PERMISSIONS))throw std::runtime_error("SFTP: тип объекта не подтверждён");
        return attributes;
    }
    void directory(const std::string& path,const Deadline& d){
        if(root.empty()||!ssh_under_root(root,path)||realpath(path,d)!=path)throw std::runtime_error("SFTP: путь вне корня или символическая ссылка");
        auto attributes=stat(path,d);if(!LIBSSH2_SFTP_S_ISDIR(attributes.permissions))throw std::runtime_error("SFTP: нужен каталог");
    }
    LIBSSH2_SFTP_ATTRIBUTES item(const std::string& path,bool dir,const Deadline& d){
        if(root.empty()||!ssh_under_root(root,path)||path==root||realpath(path,d)!=path)throw std::runtime_error("SFTP: объект вне корня или символическая ссылка");
        directory(ssh_parent(root,path),d);auto a=stat(path,d);
        if(dir?!LIBSSH2_SFTP_S_ISDIR(a.permissions):!LIBSSH2_SFTP_S_ISREG(a.permissions))throw std::runtime_error("SFTP: тип объекта изменился или не поддержан");
        return a;
    }
    void absent(const std::string& path,const Deadline& d){
        LIBSSH2_SFTP_ATTRIBUTES a{};auto r=retry([&]{return libssh2_sftp_lstat(sftp,path.c_str(),&a);},d);
        if(r==0)throw Refused("SFTP: объект существует; перезапись запрещена");
        auto e=libssh2_sftp_last_error(sftp);if(r!=LIBSSH2_ERROR_SFTP_PROTOCOL||(e!=LIBSSH2_FX_NO_SUCH_FILE&&e!=LIBSSH2_FX_NO_SUCH_PATH))throw std::runtime_error("SFTP: отсутствие целевого объекта не подтверждено");
    }
    struct Handle{Impl* owner;LIBSSH2_SFTP_HANDLE* h;~Handle(){if(h)libssh2_sftp_close_handle(h);}void close(const Deadline& d){auto r=owner->retry([&]{return libssh2_sftp_close_handle(h);},d);h=nullptr;if(r)throw std::runtime_error("SFTP: закрытие файла не подтверждено");}};
    SftpList list_impl(std::string path,const Deadline& d){
        directory(path,d);Handle handle{this,retry_ptr([&]{return libssh2_sftp_opendir(sftp,path.c_str());},d,"SFTP: каталог не открыт")};
        SftpList result;result.path=std::move(path);result.root=root;std::set<std::string> seen;std::array<char,4096> b{};
        for(unsigned i=0;i<8192;++i){
            LIBSSH2_SFTP_ATTRIBUTES a{};
            auto n=retry([&]{return libssh2_sftp_readdir(handle.h,b.data(),b.size(),&a);},d);
            if(n<0)throw std::runtime_error("SFTP: чтение каталога не завершено");
            if(n==0){handle.close(d);std::sort(result.entries.begin(),result.entries.end(),[](auto& x,auto& y){if(x.directory!=y.directory)return x.directory;return x.name<y.name;});return result;}
            if(static_cast<std::size_t>(n)>b.size())throw Abort("SFTP: некорректный размер имени");
            std::string name(b.data(),static_cast<std::size_t>(n));if(name=="."||name=="..")continue;
            if(!ssh_safe_name(name)||!(a.flags&LIBSSH2_SFTP_ATTR_PERMISSIONS)||(!LIBSSH2_SFTP_S_ISREG(a.permissions)&&!LIBSSH2_SFTP_S_ISDIR(a.permissions))||!seen.insert(name).second){++result.skipped;continue;}
            if(result.entries.size()>=4096)throw std::runtime_error("SFTP: предел каталога 4096 записей");
            SftpEntry e;e.name=name;e.path=ssh_child(result.path,name);e.directory=LIBSSH2_SFTP_S_ISDIR(a.permissions)!=0;if(!e.directory&&(a.flags&LIBSSH2_SFTP_ATTR_SIZE))e.bytes=a.filesize;result.entries.push_back(std::move(e));
        }throw std::runtime_error("SFTP: предел чтения каталога");
    }
};
SshClient::SshClient(std::unique_ptr<Impl> p):impl_(std::move(p)){}
SshClient::~SshClient()=default;
SshHostKey SshClient::probe(std::string host,unsigned short port,std::stop_token stop){auto p=std::make_unique<Impl>();p->handshake(std::move(host),port,deadline(stop,18));return p->observed;}
std::shared_ptr<SshClient> SshClient::connect(std::string host,unsigned short port,std::string pin,SshAuth auth,std::stop_token stop){
    if(!ssh_pin_valid(pin))throw std::invalid_argument("Введите проверенный SHA256: отпечаток ключа сервера");
    auto p=std::make_unique<Impl>();auto d=deadline(stop,25);p->handshake(std::move(host),port,d);p->authenticate(pin,auth,d);return std::shared_ptr<SshClient>(new SshClient(std::move(p)));
}
SshHostKey SshClient::probe_scoped(std::shared_ptr<SshScopeLease> lease,std::stop_token stop){
    if(!lease)throw Abort("SSH: отсутствует локальный владелец");lease->impl_->claim();
    try{std::stop_callback stopped(stop,[lease]{lease->revoke();});lease->impl_->require(true);auto p=std::make_unique<Impl>(lease);p->handshake(lease->impl_->peer,lease->impl_->port,p->make_deadline(stop,18));return p->observed;}catch(...){lease->revoke();throw;}
}
std::shared_ptr<SshClient> SshClient::connect_scoped(std::shared_ptr<SshScopeLease> lease,std::string pin,std::function<SshAuth()> release_auth,std::stop_token stop){
    if(!lease||!release_auth||!ssh_pin_valid(pin))throw Abort("SSH: локальный владелец или проверенный отпечаток отсутствует");
    lease->impl_->claim(); // reject reuse before registering a cancellation callback for this lease
    try{
        std::stop_callback stopped(stop,[lease]{lease->revoke();});lease->impl_->require(true);auto p=std::make_unique<Impl>(lease);auto d=p->make_deadline(stop,25);
        p->handshake(lease->impl_->peer,lease->impl_->port,d);
        if(!ssh_pin_matches(pin,p->observed.fingerprint))throw Abort("SSH: отпечаток ключа не совпал. Учётные данные не запрошены");
        d.check();lease->impl_->confirm_socket(p->socket.h);p->latch_approved_hostkey(pin);auto auth=release_auth();d.check();lease->impl_->confirm_socket(p->socket.h);p->authenticate(pin,auth,d);
        return std::shared_ptr<SshClient>(new SshClient(std::move(p)));
    }catch(...){lease->revoke();throw;}
}
bool SshClient::connected()const{return impl_&&impl_->usable.load()&&(!impl_->scope_lease||!impl_->scope_lease->revoked());}
SshHostKey SshClient::key()const{return impl_->observed;}
SshExec SshClient::exec(std::string command,std::stop_token stop){auto& p=*impl_;Wipe clear{command};
    if(command.empty()||command.size()>4096||command.find('\0')!=std::string::npos)throw std::invalid_argument("SSH: команда 1–4096 байт");
    return p.operation(stop,[&]{
        auto d=p.make_deadline(stop,60);
        auto channel=p.retry_ptr([&]{return libssh2_channel_open_session(p.session);},d,"SSH: канал не открыт");
        struct Close{LIBSSH2_CHANNEL* h;~Close(){if(h)libssh2_channel_free(h);}} close{channel};
        if(p.retry([&]{return libssh2_channel_exec(channel,command.c_str());},d)!=0)throw std::runtime_error("SSH: команда не принята");
        if(p.retry([&]{return libssh2_channel_send_eof(channel);},d)!=0)throw Abort("SSH: не удалось закрыть stdin");
        std::string raw;Wipe wipe_raw{raw};std::array<char,16384> buffer{};
        for(;;){
            d.check();bool progress=false;
            for(int stream:{0,SSH_EXTENDED_DATA_STDERR}){
                auto n=libssh2_channel_read_ex(channel,stream,buffer.data(),buffer.size());
                if(n==LIBSSH2_ERROR_EAGAIN||n==0)continue;if(n<0)throw Abort("SSH: чтение команды прервано");
                if(static_cast<std::size_t>(n)>1024*1024-raw.size())throw Abort("SSH: предел вывода 1 МБ; сеанс закрыт");
                raw.append(buffer.data(),static_cast<std::size_t>(n));progress=true;
            }
            if(!progress){if(libssh2_channel_eof(channel))break;p.wait(d);}
        }
        if(p.retry([&]{return libssh2_channel_close(channel);},d)!=0||p.retry([&]{return libssh2_channel_wait_closed(channel);},d)!=0)throw Abort("SSH: завершение канала не подтверждено");
        SshExec result;result.output=ssh_display_text(raw,4*1024*1024);if(libssh2_channel_has_exit_status(channel))result.exit_status=libssh2_channel_get_exit_status(channel);
        if(p.retry([&]{return libssh2_channel_free(channel);},d)!=0){close.h=nullptr;throw Abort("SSH: канал не освобождён");}close.h=nullptr;return result;
    });
}
SftpList SshClient::open_files(std::optional<std::string> requested,std::stop_token stop){auto& p=*impl_;
    return p.operation(stop,[&]{auto d=p.make_deadline(stop,30);p.ensure_sftp(d);auto path=requested?ssh_path(*requested):".";
        auto canonical=p.realpath(path,d);p.root=canonical;return p.list_impl(canonical,d);});
}
SftpList SshClient::list(std::string path,std::stop_token stop){auto& p=*impl_;return p.operation(stop,[&]{auto d=p.make_deadline(stop,30);p.ensure_sftp(d);return p.list_impl(ssh_path(path),d);});}
std::uint64_t SshClient::download(const SftpEntry& entry,const std::filesystem::path& dest,std::stop_token stop){auto& p=*impl_;
    return p.operation(stop,[&]{auto d=p.make_deadline(stop,180);p.ensure_sftp(d);if(entry.directory)throw std::invalid_argument("SFTP: выберите файл");auto path=ssh_path(entry.path);auto a=p.item(path,false,d);
        if(!(a.flags&LIBSSH2_SFTP_ATTR_SIZE)||a.filesize>file_limit||(entry.bytes&&a.filesize!=*entry.bytes))throw std::runtime_error("SFTP: размер изменился или превышен предел 256 МБ");
        LocalDownload file(dest);Impl::Handle handle{&p,p.retry_ptr([&]{return libssh2_sftp_open(p.sftp,path.c_str(),LIBSSH2_FXF_READ,0);},d,"SFTP: файл не открыт")};
        LIBSSH2_SFTP_ATTRIBUTES opened{};if(p.retry([&]{return libssh2_sftp_fstat(handle.h,&opened);},d)!=0||!(opened.flags&LIBSSH2_SFTP_ATTR_SIZE)||opened.filesize!=a.filesize||!(opened.flags&LIBSSH2_SFTP_ATTR_PERMISSIONS)||!LIBSSH2_SFTP_S_ISREG(opened.permissions))throw std::runtime_error("SFTP: открытый файл изменился");
        std::array<char,65536> buffer{};std::uint64_t total=0;
        for(;;){auto n=p.retry([&]{return libssh2_sftp_read(handle.h,buffer.data(),buffer.size());},d);if(n==0)break;if(n<0||static_cast<std::uint64_t>(n)>a.filesize-total)throw std::runtime_error("SFTP: неполный или изменившийся файл");file.write(buffer.data(),static_cast<DWORD>(n));total+=n;}
        if(total!=a.filesize)throw std::runtime_error("SFTP: размер файла не совпал");handle.close(d);d.check();file.finish();return total;
    });
}
std::uint64_t SshClient::upload(std::string directory,const std::filesystem::path& local,std::stop_token stop){auto& p=*impl_;
    return p.operation(stop,[&]{auto d=p.make_deadline(stop,180);p.ensure_sftp(d);auto base=ssh_path(directory);p.directory(base,d);auto path=ssh_child(base,utf8(local.filename().wstring()));p.absent(path,d);
        LocalHandle file;auto bytes=regular_local(file,local,file_limit);std::random_device random;auto temp=ssh_child(base,".contour-upload-"+std::to_string(random())+"-"+std::to_string(random()));
        Impl::Handle handle{&p,p.retry_ptr([&]{return libssh2_sftp_open(p.sftp,temp.c_str(),LIBSSH2_FXF_WRITE|LIBSSH2_FXF_CREAT|LIBSSH2_FXF_EXCL,0600);},d,"SFTP: не удалось создать отдельный временный файл")};
        try{
            std::array<char,65536> buffer{};std::uint64_t total=0;
            while(total<bytes){d.check();DWORD n=0;if(!ReadFile(file.h,buffer.data(),static_cast<DWORD>(std::min<std::uint64_t>(buffer.size(),bytes-total)),&n,nullptr)||!n)throw std::runtime_error("SFTP: не удалось прочитать локальный файл");
                std::size_t pos=0;while(pos<n){auto written=p.retry([&]{return libssh2_sftp_write(handle.h,buffer.data()+pos,n-pos);},d);if(written<=0)throw std::runtime_error("SFTP: запись не подтверждена");pos+=static_cast<std::size_t>(written);}total+=n;}
            handle.close(d);p.absent(path,d);
            if(p.retry([&]{return libssh2_sftp_rename_ex(p.sftp,temp.data(),static_cast<unsigned>(temp.size()),path.data(),static_cast<unsigned>(path.size()),0);},d)!=0)throw std::runtime_error("SFTP: публикация нового файла не подтверждена");
            auto confirmed=p.stat(path,d);if(!(confirmed.flags&LIBSSH2_SFTP_ATTR_SIZE)||confirmed.filesize!=total)throw Abort("SFTP: сервер не подтвердил размер опубликованного файла");
            return total;
        }catch(...){
            // After interruption a libssh2 state machine may still be pending.
            // Do not send further remote commands; close the session instead.
            // Our exclusively created .contour-upload-* can be inspected by
            // the user on reconnection, and the final file was not overwritten.
            handle.h=nullptr;
            throw Abort("SFTP: загрузка не подтверждена; возможен временный объект "+ssh_display_text(temp,600));
        }
    });
}
void SshClient::mkdir(std::string directory,std::string name,std::stop_token stop){auto& p=*impl_;p.operation(stop,[&]{auto d=p.make_deadline(stop,20);p.ensure_sftp(d);auto base=ssh_path(directory);p.directory(base,d);auto path=ssh_child(base,name);p.absent(path,d);if(p.retry([&]{return libssh2_sftp_mkdir(p.sftp,path.c_str(),0700);},d)!=0)throw std::runtime_error("SFTP: папка не создана");});}
void SshClient::rename(const SftpEntry& entry,std::string name,std::stop_token stop){auto& p=*impl_;p.operation(stop,[&]{auto d=p.make_deadline(stop,20);p.ensure_sftp(d);auto path=ssh_path(entry.path);p.item(path,entry.directory,d);auto dest=ssh_child(ssh_parent(p.root,path),name);p.absent(dest,d);if(p.retry([&]{return libssh2_sftp_rename_ex(p.sftp,path.data(),static_cast<unsigned>(path.size()),dest.data(),static_cast<unsigned>(dest.size()),0);},d)!=0)throw std::runtime_error("SFTP: переименование не подтверждено");});}
void SshClient::remove(const SftpEntry& entry,std::stop_token stop){auto& p=*impl_;p.operation(stop,[&]{auto d=p.make_deadline(stop,20);p.ensure_sftp(d);auto path=ssh_path(entry.path);p.item(path,entry.directory,d);auto r=p.retry([&]{return entry.directory?libssh2_sftp_rmdir(p.sftp,path.c_str()):libssh2_sftp_unlink(p.sftp,path.c_str());},d);if(r!=0)throw std::runtime_error("SFTP: удаление не подтверждено; папки только пустые");});}
}
