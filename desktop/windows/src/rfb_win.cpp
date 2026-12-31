#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <atomic>
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include <bcrypt.h>
#include "contour/rfb_win.hpp"
#include "contour/lan_plan.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <mutex>
#include <set>
#include <stop_token>
#include <thread>
#include <stdexcept>
namespace contour {
namespace {
using B=std::vector<std::uint8_t>;using Clock=std::chrono::steady_clock;
struct Cancel{};
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Sock{SOCKET h=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);~Sock(){if(h!=INVALID_SOCKET)closesocket(h);}};
struct Wipe {std::string& s;~Wipe(){if(!s.empty())SecureZeroMemory(s.data(),s.size());}};
struct WipeBytes {B& bytes;bool active=true;~WipeBytes(){if(active&&!bytes.empty())SecureZeroMemory(bytes.data(),bytes.size());}};
void wipe_pixels(RfbFrame& frame)noexcept{if(!frame.bgra.empty())SecureZeroMemory(frame.bgra.data(),frame.bgra.size());}
struct WipeFrame {RfbFrame& frame;bool active;~WipeFrame(){if(active)wipe_pixels(frame);}};
std::shared_ptr<const RfbFrame> scoped_frame(const RfbFrame& frame){
    // Wipe only after the final immutable reader releases its copy.
    return std::shared_ptr<const RfbFrame>(new RfbFrame(frame),[](const RfbFrame* value){auto* owned=const_cast<RfbFrame*>(value);wipe_pixels(*owned);delete owned;});
}
unsigned u16(const B& d,std::size_t off=0){return (unsigned(d[off])<<8)|d[off+1];}
std::uint32_t u32(const B& d,std::size_t off=0){return (std::uint32_t(d[off])<<24)|(std::uint32_t(d[off+1])<<16)|(std::uint32_t(d[off+2])<<8)|d[off+3];}
B des_response(const B& challenge,const std::string& password){
    if(challenge.size()!=16||password.empty()||password.size()>8||std::any_of(password.begin(),password.end(),[](unsigned char c){return c<32||c>126;}))throw std::invalid_argument("Обычный VNC: пароль 1–8 ASCII символов");
    struct Algo {BCRYPT_ALG_HANDLE h{};~Algo(){if(h)BCryptCloseAlgorithmProvider(h,0);}} alg;
    auto ensure=[](NTSTATUS st){if(st<0)throw std::runtime_error("VNC DES недоступен в Windows CNG");};
    ensure(BCryptOpenAlgorithmProvider(&alg.h,BCRYPT_DES_ALGORITHM,nullptr,0));
    ensure(BCryptSetProperty(alg.h,BCRYPT_CHAINING_MODE,reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)),sizeof(BCRYPT_CHAIN_MODE_ECB),0));
    DWORD required=0,got=0;ensure(BCryptGetProperty(alg.h,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&required),sizeof(required),&got,0));if(!required||required>65536)throw std::runtime_error("Некорректная длина ключа CNG");
    B storage(required,0);std::array<std::uint8_t,8> secret{};struct Clear{B& object;std::array<std::uint8_t,8>& key;~Clear(){SecureZeroMemory(object.data(),object.size());SecureZeroMemory(key.data(),key.size());}} clear{storage,secret};
    struct Key {BCRYPT_KEY_HANDLE h{};~Key(){if(h)BCryptDestroyKey(h);}} key;
    for(std::size_t i=0;i<password.size();++i)secret[i]=rfb_reverse_bits(static_cast<std::uint8_t>(password[i]));
    ensure(BCryptGenerateSymmetricKey(alg.h,&key.h,storage.data(),required,secret.data(),static_cast<ULONG>(secret.size()),0));
    B response(16);WipeBytes clear_response{response};ULONG out=0;ensure(BCryptEncrypt(key.h,const_cast<PUCHAR>(challenge.data()),16,nullptr,nullptr,0,response.data(),16,&out,0));if(out!=16)throw std::runtime_error("Некорректный DES ответ");
    // Destroy before zeroing caller-owned key object storage.
    BCryptDestroyKey(key.h);key.h=nullptr;clear_response.active=false;return response;
}
}
struct RfbScopeLease::Impl {
    std::optional<LanScope> scope;std::string source,peer,scope_digest,route_digest;unsigned short port=0;unsigned index=0;
    std::function<bool()> owner;std::atomic_bool invalid=false;mutable std::mutex socket_mutex;SOCKET active=INVALID_SOCKET;bool used=false;
    std::optional<RfbScopedReceipt> observed;Clock::time_point last{};
    Impl(std::optional<LanScope> s,std::string local,std::string target,unsigned short p,unsigned i,std::string sd,std::string rd,std::function<bool()> valid):scope(std::move(s)),source(std::move(local)),peer(std::move(target)),scope_digest(std::move(sd)),route_digest(std::move(rd)),port(p),index(i),owner(std::move(valid)){}
    void revoke()noexcept{invalid.store(true);std::lock_guard lock(socket_mutex);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);}
    bool current(bool exact=false)noexcept{
        try{
            if(invalid.load()||!owner||!owner())throw Cancel{};
            const auto now=Clock::now();
            if(scope&&(exact||last==Clock::time_point{}||now-last>=std::chrono::milliseconds(500))){
                last=now;const auto state=observe_network_scope();
                if(!state.owns_exact_scope(*scope)||std::count_if(state.scopes.begin(),state.scopes.end(),[&](const auto& current){return current.hardware&&lan_scope_receipt_key(current)==lan_scope_receipt_key(*scope);})!=1||!state.has_local_socket_source(source)||state.scope_digest(*scope)!=scope_digest||state.route_digest!=route_digest||!lan_guided_target(*scope,peer)||!lan_endpoint_onlink(*scope,peer))throw Cancel{};
            }
            if(invalid.load()||!owner())throw Cancel{};return true;
        }catch(...){revoke();return false;}
    }
    void require(bool exact=false){if(!current(exact))throw Cancel{};}
    void locked_owner(){
        bool ok=false;try{ok=!invalid.load()&&owner&&owner();}catch(...){}
        if(!ok){invalid.store(true);if(active!=INVALID_SOCKET)shutdown(active,SD_BOTH);throw Cancel{};}
    }
    void claim(){std::lock_guard lock(socket_mutex);if(invalid.load()||used)throw std::runtime_error("VNC: локальный контекст отозван или уже использован");used=true;}
    void attach(SOCKET s){require(true);std::lock_guard lock(socket_mutex);locked_owner();if(!used||active!=INVALID_SOCKET||s==INVALID_SOCKET)throw Cancel{};active=s;}
    void detach(SOCKET s)noexcept{std::lock_guard lock(socket_mutex);if(active==s)active=INVALID_SOCKET;}
    void bind_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw Cancel{};
        DWORD network_index=htonl(index),actual=0;int len=sizeof(actual);
        if(!index||setsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<const char*>(&network_index),sizeof(network_index))||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("VNC: выбранный LAN-интерфейс не подтверждён");
        sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(Subnet4::ip(source));
        if(bind(s,reinterpret_cast<const sockaddr*>(&local),sizeof(local)))throw std::runtime_error("VNC: исходный адрес недоступен");
    }
    int start_connect(SOCKET s,const sockaddr* remote,int len){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw Cancel{};return ::connect(s,remote,len);
    }
    void confirm_socket(SOCKET s){
        require(true);std::lock_guard lock(socket_mutex);locked_owner();if(active!=s)throw Cancel{};
        sockaddr_in local{},remote{};int l=sizeof(local),r=sizeof(remote);DWORD actual=0;int len=sizeof(actual);
        if(getsockname(s,reinterpret_cast<sockaddr*>(&local),&l)||getpeername(s,reinterpret_cast<sockaddr*>(&remote),&r)||local.sin_family!=AF_INET||remote.sin_family!=AF_INET||l!=sizeof(local)||r!=sizeof(remote)||!local.sin_port||ntohs(remote.sin_port)!=port||Subnet4::text(ntohl(local.sin_addr.s_addr))!=source||Subnet4::text(ntohl(remote.sin_addr.s_addr))!=peer||getsockopt(s,IPPROTO_IP,IP_UNICAST_IF,reinterpret_cast<char*>(&actual),&len)||len!=sizeof(actual)||actual!=index)throw std::runtime_error("VNC: точная локальная конечная точка не подтверждена");
        observed=RfbScopedReceipt{source,peer,port,ntohs(local.sin_port),index};
    }
    template<class F>auto io(SOCKET s,F call){
        require();std::lock_guard lock(socket_mutex);locked_owner();if(active!=s||!observed)throw Cancel{};return call();
    }
    // Serialize frame publication with exact revocation, with no network or
    // external callback under the socket lock. Consumer state() checks the
    // atomic revoked flag again; a previously returned copy is caller-owned.
    template<class F>void publish(F call){
        require();std::lock_guard lock(socket_mutex);locked_owner();if(active==INVALID_SOCKET||!observed)throw Cancel{};call();
    }
};
RfbScopeLease::RfbScopeLease(std::unique_ptr<Impl> p):impl_(std::move(p)){}
RfbScopeLease::~RfbScopeLease(){revoke();}
void RfbScopeLease::revoke()noexcept{if(impl_)impl_->revoke();}
bool RfbScopeLease::revoked()const noexcept{return !impl_||impl_->invalid.load();}
std::optional<RfbScopedReceipt> RfbScopeLease::receipt()const{if(!impl_)return {};std::lock_guard lock(impl_->socket_mutex);return impl_->observed;}
std::shared_ptr<RfbScopeLease> RfbScopeLease::for_lan(const LanScope& scope,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner){
    if(!port||!owner||network_receipt_material(scope_digest,"rfb",1,1).empty()||network_receipt_material(route_digest,"rfb",1,1).empty()||!scope.interface_index||!lan_guided_target(scope,peer)||Subnet4::text(Subnet4::ip(peer))!=peer)throw std::invalid_argument("VNC: точный локальный адрес или владелец не подтверждён");
    return std::shared_ptr<RfbScopeLease>(new RfbScopeLease(std::make_unique<Impl>(scope,scope.source,std::move(peer),port,scope.interface_index,std::move(scope_digest),std::move(route_digest),std::move(owner))));
}
std::shared_ptr<RfbScopeLease> RfbScopeLease::loopback_fixture(unsigned short port,std::function<bool()> owner){
    if(port<1024||!owner)throw std::invalid_argument("VNC: неверная fixture конечная точка");
    SOCKADDR_INET source{},target{},selected{};source.Ipv4.sin_family=target.Ipv4.sin_family=AF_INET;source.Ipv4.sin_addr.s_addr=target.Ipv4.sin_addr.s_addr=htonl(0x7f000001u);MIB_IPFORWARD_ROW2 route{};
    if(GetBestRoute2(nullptr,0,&source,&target,0,&route,&selected)!=NO_ERROR||!route.InterfaceIndex||selected.si_family!=AF_INET||selected.Ipv4.sin_addr.s_addr!=source.Ipv4.sin_addr.s_addr)throw std::runtime_error("VNC: loopback fixture маршрут отсутствует");
    MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=route.InterfaceIndex;if(GetIfEntry2(&adapter)!=NO_ERROR||adapter.Type!=IF_TYPE_SOFTWARE_LOOPBACK)throw std::runtime_error("VNC: fixture не на loopback");
    return std::shared_ptr<RfbScopeLease>(new RfbScopeLease(std::make_unique<Impl>(std::nullopt,"127.0.0.1","127.0.0.1",port,route.InterfaceIndex,"","",std::move(owner))));
}
struct NativeRfb::Impl {
    class Wire{
        Sock sock_;std::stop_token stop_;std::shared_ptr<RfbScopeLease> scope_;
    public:
        explicit Wire(std::stop_token stop,std::shared_ptr<RfbScopeLease> scope={}):stop_(stop),scope_(std::move(scope)){
            if(sock_.h==INVALID_SOCKET)throw std::runtime_error("Не удалось создать VNC-сокет");u_long on=1;if(ioctlsocket(sock_.h,FIONBIO,&on))throw std::runtime_error("VNC сокет");
            if(scope_){scope_->impl_->attach(sock_.h);try{scope_->impl_->bind_socket(sock_.h);}catch(...){scope_->revoke();scope_->impl_->detach(sock_.h);throw;}}
        }
        ~Wire(){if(scope_){scope_->revoke();scope_->impl_->detach(sock_.h);}}
        void confirm(){if(scope_)scope_->impl_->confirm_socket(sock_.h);}
        std::string release_password(const std::function<std::string()>& provider){
            if(!scope_||!provider)throw std::runtime_error("VNC: отсутствует явный источник пароля");
            // Exact same-socket gate before the short in-process provider.
            // Never hold the socket lock across caller code; revoke remains
            // immediate even if a provider is unexpectedly delayed. The
            // caller must re-confirm before DES and the guarded send.
            confirm();check();return provider();
        }
        void check(){if(stop_.stop_requested())throw Cancel{};if(scope_)scope_->impl_->require();}
        void wait(bool writing,Clock::time_point deadline,const std::function<void()>& pump={}){
            for(;;){check();if(Clock::now()>=deadline)throw std::runtime_error("Тайм-аут VNC");if(pump)pump();
                fd_set ready{},err{};FD_ZERO(&ready);FD_ZERO(&err);FD_SET(sock_.h,&ready);FD_SET(sock_.h,&err);timeval timeout{0,100000};
                auto n=select(0,writing?nullptr:&ready,writing?&ready:nullptr,&err,&timeout);if(scope_)check();if(n<0||FD_ISSET(sock_.h,&err))throw std::runtime_error("Ошибка VNC соединения");if(n>0&&FD_ISSET(sock_.h,&ready))return;}
        }
        void connect(std::uint32_t host,unsigned short port){
            sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(host);a.sin_port=htons(port);
            if((scope_?scope_->impl_->start_connect(sock_.h,reinterpret_cast<const sockaddr*>(&a),sizeof(a)) : ::connect(sock_.h,reinterpret_cast<const sockaddr*>(&a),sizeof(a)))==SOCKET_ERROR){
                if(WSAGetLastError()!=WSAEWOULDBLOCK)throw std::runtime_error("VNC TCP подключение отклонено");
                wait(true,Clock::now()+std::chrono::seconds(5));int error=0,size=sizeof(error);if(getsockopt(sock_.h,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&size)||error)throw std::runtime_error("VNC TCP подключение не подтверждено");
            }confirm();
        }
        void send(std::span<const std::uint8_t> bytes){
            auto until=Clock::now()+std::chrono::seconds(5);std::size_t offset=0;
            while(offset<bytes.size()){wait(true,until);auto call=[&]{return ::send(sock_.h,reinterpret_cast<const char*>(bytes.data()+offset),static_cast<int>(std::min<std::size_t>(bytes.size()-offset,65536)),0);};auto n=scope_?scope_->impl_->io(sock_.h,call):call();if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0){if(scope_)check();throw std::runtime_error("VNC отправка прервана");}offset+=n;}
        }
        B read(std::size_t count,Clock::time_point until,const std::function<void()>& pump={}){
            if(count>rfb_frame_limit*4)throw std::runtime_error("VNC: превышен лимит данных");B data(count);WipeBytes partial{data,bool(scope_)};std::size_t pos=0;
            while(pos<count){wait(false,until,pump);auto call=[&]{return recv(sock_.h,reinterpret_cast<char*>(data.data()+pos),static_cast<int>(std::min<std::size_t>(count-pos,65536)),0);};auto n=scope_?scope_->impl_->io(sock_.h,call):call();if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0){if(scope_)check();throw std::runtime_error("VNC сервер закрыл соединение");}pos+=n;}partial.active=false;return data;
        }
    };
    mutable std::mutex mutex;RfbState state;std::deque<B> inputs;std::set<std::uint32_t> pressed;unsigned pointer_mask=0,pointer_x=0,pointer_y=0;
    std::jthread worker;std::function<void()> changed;std::shared_ptr<RfbScopeLease> scoped;
    void notify(bool terminal=false){
        const bool is_scoped=bool(scoped);
        try{
            std::function<void()> callback;{std::lock_guard lock(mutex);if(scoped&&scoped->revoked()&&!terminal)return;callback=changed;}
            // Notification carries no frame/credential. A callback already in
            // flight may complete; consumer must re-read state / exact owner.
            if(callback)callback();
        }catch(...){if(!is_scoped)throw;}
    }
    void publish(RfbState next){
        if(scoped){
            scoped->impl_->publish([&]{std::lock_guard lock(mutex);if(scoped->revoked())throw Cancel{};next.control=false;state=std::move(next);});
        }else {std::lock_guard lock(mutex);if(state.control&&(!next.frame||next.phase!=RfbPhase::ready))release_control();next.control=state.control&&next.phase==RfbPhase::ready&&next.frame!=nullptr;state=std::move(next);}
        notify();
    }
    void set_status(RfbPhase phase,std::string message){RfbState next;next.phase=phase;next.note=std::move(message);publish(std::move(next));}
    void terminal(RfbPhase phase,std::string message){
        if(!scoped){set_status(phase,std::move(message));return;}
        scoped->revoke();
        {std::lock_guard lock(mutex);state={};state.phase=phase;state.note=std::move(message);inputs.clear();pressed.clear();pointer_mask=0;}
        notify(true);
    }
    void enqueue(B b){if(inputs.size()>=512){if(worker.joinable())worker.request_stop();return;}inputs.push_back(std::move(b));}
    void release_control(){
        for(auto key:pressed)enqueue(rfb_key(key,false));pressed.clear();if(pointer_mask)enqueue(rfb_pointer(pointer_x,pointer_y,0));pointer_mask=0;state.control=false;
    }
    void run(std::stop_token stop,std::uint32_t host,unsigned short port,std::string password,std::shared_ptr<RfbScopeLease> scope={},RfbAuthMode mode=RfbAuthMode::none,std::function<std::string()> provider={}){
        Wipe wipe{password};const bool wants_password=scope?mode==RfbAuthMode::classic_password:!password.empty();
        std::stop_callback stopped(stop,[scope]{if(scope)scope->revoke();});
        try{
            // The owned physical precondition precedes socket allocation.
            if(scope)scope->impl_->require(true);
            Wsa w;Wire wire(stop,scope);wire.connect(host,port);auto handshake=Clock::now()+std::chrono::seconds(20);
            auto banner=wire.read(12,handshake);auto version=rfb_version(std::string_view(reinterpret_cast<const char*>(banner.data()),banner.size()));auto minor=rfb_minor(version);wire.send({reinterpret_cast<const std::uint8_t*>(version.data()),version.size()});
            unsigned security=0;
            if(minor==3)security=u32(wire.read(4,handshake));
            else {auto count=wire.read(1,handshake)[0];if(!count)throw std::runtime_error("VNC сервер отказал в выборе протокола безопасности");
                auto options=wire.read(count,handshake);security=wants_password?2:1;if(std::find(options.begin(),options.end(),security)==options.end())throw std::runtime_error(!wants_password?"Сервер требует пароль или неподдерживаемую защиту":"Сервер не предлагает парольную VNC-аутентификацию");
                wire.send(B{static_cast<std::uint8_t>(security)});
            }
            if(security!=1&&security!=2)throw std::runtime_error("Неподдерживаемый режим безопасности VNC");
            if((security==1&&wants_password)||(security==2&&!wants_password))throw std::runtime_error("Режим безопасности VNC не совпадает с выбранным");
            if(security==2){
                auto challenge=wire.read(16,handshake);WipeBytes clear_challenge{challenge,bool(scope)};
                if(scope){if(Clock::now()>=handshake)throw std::runtime_error("VNC: истёк срок проверки");password=wire.release_password(provider);provider={};wire.confirm();if(Clock::now()>=handshake)throw std::runtime_error("VNC: истёк срок проверки");}
                auto response=des_response(challenge,password);WipeBytes clear_response{response};wire.send(response);
            }
            if(security==2||minor>=8){if(u32(wire.read(4,handshake))!=0)throw std::runtime_error("VNC аутентификация отклонена");}
            if(!password.empty())SecureZeroMemory(password.data(),password.size());password.clear();
            wire.send(B{1}); // shared session, do not disconnect other clients
            auto init=wire.read(24,handshake);RfbFrame frame;WipeFrame clear_frame{frame,bool(scope)};frame.resize(u16(init),u16(init,2));auto length=u32(init,20);if(length>4096)throw std::runtime_error("Слишком длинное имя VNC");
            auto name_bytes=wire.read(length,handshake);WipeBytes clear_name{name_bytes,bool(scope)};std::string name;for(auto c:name_bytes){name+=c>=32&&c<127?static_cast<char>(c):'?';if(name.size()>=120)break;}
            wire.send(rfb_pixel_format());wire.send(rfb_encodings());wire.send(rfb_update_request(frame.width,frame.height,false));
            RfbState ready;ready.phase=RfbPhase::ready;ready.note="Подключено; ожидаются пиксели";ready.name=name;ready.width=frame.width;ready.height=frame.height;publish(ready);
            auto pump=[&]{if(scope)return;std::deque<B> work;{std::lock_guard lock(mutex);work.swap(inputs);}for(auto& message:work)wire.send(message);};
            for(;;){
                auto type=wire.read(1,Clock::time_point::max(),pump)[0];auto until=Clock::now()+std::chrono::seconds(20);
                if(type==0){
                    auto header=wire.read(3,until,pump);auto count=u16(header,1);if(count>2048)throw std::runtime_error("Слишком много VNC прямоугольников");std::uint64_t payload=0;bool resized=false;
                    for(unsigned i=0;i<count;++i){auto rect=rfb_rect(wire.read(12,until,pump));
                        if(rect.encoding==0){
                            if(!rect.width||!rect.height||rect.x>=frame.width||rect.y>=frame.height||rect.width>frame.width-rect.x||rect.height>frame.height-rect.y)throw std::runtime_error("Прямоугольник за пределами VNC экрана");
                            auto bytes=std::uint64_t(rect.width)*rect.height*4;if(bytes>rfb_frame_limit*4||payload+bytes>64ull*1024*1024)throw std::runtime_error("Превышен лимит кадра VNC");
                            payload+=bytes;auto pixels=wire.read(static_cast<std::size_t>(bytes),until,pump);WipeBytes clear_pixels{pixels,bool(scope)};frame.raw(rect,pixels);
                        }else if(rect.encoding==1){auto source=wire.read(4,until,pump);frame.copy(rect,u16(source),u16(source,2));}
                        else if(rect.encoding==-223){if(i+1!=count)throw std::runtime_error("DesktopSize не последним");if(scope)wipe_pixels(frame);frame.resize(rect.width,rect.height);resized=true;}
                        else throw std::runtime_error("Неподдерживаемое кодирование VNC");
                    }
                    ready.width=frame.width;ready.height=frame.height;ready.note=frame.has_pixels?"Получены пиксели RFB":"Размер изменился; ожидание пикселей";if(frame.has_pixels){if(scope)ready.frame=scoped_frame(frame);else ready.frame=std::make_shared<RfbFrame>(frame);}else ready.frame.reset();publish(ready);
                    // Bound update rate, but keep input responsive while waiting.
                    auto next=Clock::now()+std::chrono::milliseconds(80);while(Clock::now()<next){wire.check();pump();std::this_thread::sleep_for(std::chrono::milliseconds(10));}
                    wire.send(rfb_update_request(frame.width,frame.height,frame.has_pixels&&!resized));
                }else if(type==2){/* remote bell, no automatic action */}
                else if(type==3){auto header=wire.read(7,until,pump);auto count=u32(header,3);if(count>65536)throw std::runtime_error("VNC clipboard превышает лимит");auto ignored=wire.read(count,until,pump);WipeBytes clear_clipboard{ignored,bool(scope)};/* no clipboard access */}
                else throw std::runtime_error("Неподдерживаемое сообщение VNC");
            }
        }catch(const Cancel&){terminal(RfbPhase::off,"Отключено");}
        catch(const std::exception& e){terminal(stop.stop_requested()?RfbPhase::off:RfbPhase::error,stop.stop_requested()?"Отключено":scope?"Локальный сеанс VNC не подтверждён":e.what());}
        catch(...){if(!scope)throw;terminal(RfbPhase::error,"Локальный сеанс VNC не подтверждён");}
        {std::lock_guard lock(mutex);inputs.clear();pressed.clear();pointer_mask=0;state.control=false;}
    }
};
NativeRfb::NativeRfb():impl_(std::make_unique<Impl>()){}
NativeRfb::~NativeRfb(){stop();}
void NativeRfb::start(std::string host,unsigned short port,std::string password,std::function<void()> changed){
    Wipe wipe{password};stop();auto address=Subnet4::ip(host);if((address>>24)!=127&&!private_lan_ipv4(address))throw std::invalid_argument("Обычный VNC только на явно выбранном частном IPv4 адресе или localhost");
    if(!port)throw std::invalid_argument("Некорректный VNC порт");
    auto& p=*impl_;p.changed=std::move(changed);p.set_status(RfbPhase::connecting,"Подключение VNC…");
    p.worker=std::jthread([&p,address,port,password=std::move(password)](std::stop_token stop) mutable {p.run(stop,address,port,std::move(password));if(!password.empty())SecureZeroMemory(password.data(),password.size());});
}
void NativeRfb::start_scoped(std::shared_ptr<RfbScopeLease> lease,RfbAuthMode mode,std::function<std::string()> provider,std::function<void()> changed){
    if(!lease||(mode!=RfbAuthMode::none&&mode!=RfbAuthMode::classic_password)||(mode==RfbAuthMode::classic_password)!=bool(provider))throw std::invalid_argument("VNC: требуется отдельный явный способ входа");
    auto& p=*impl_;if(p.worker.joinable())throw std::runtime_error("VNC: предыдущий сеанс ещё не освобождён");
    lease->impl_->claim(); // duplicate caller cannot revoke a previously owned live session
    const auto host=Subnet4::ip(lease->impl_->peer);const auto port=lease->impl_->port;
    {std::lock_guard lock(p.mutex);p.scoped=lease;p.changed=std::move(changed);p.state={};p.state.phase=RfbPhase::connecting;p.state.note="Подключение локального VNC…";p.inputs.clear();p.pressed.clear();p.pointer_mask=0;}
    try{p.worker=std::jthread([&p,lease,host,port,mode,provider=std::move(provider)](std::stop_token stop)mutable{p.run(stop,host,port,{},lease,mode,std::move(provider));});}
    catch(...){lease->revoke();std::lock_guard lock(p.mutex);p.state={};p.scoped.reset();p.changed={};throw;}
}
void NativeRfb::request_stop_scoped()noexcept{
    auto& p=*impl_;std::shared_ptr<RfbScopeLease> lease;{std::lock_guard lock(p.mutex);lease=p.scoped;}if(!lease)return;
    lease->revoke();if(p.worker.joinable())p.worker.request_stop();
    {std::lock_guard lock(p.mutex);p.state={};p.inputs.clear();p.pressed.clear();p.pointer_mask=0;}
}
void NativeRfb::stop(){auto& p=*impl_;request_stop_scoped();if(p.worker.joinable()){p.worker.request_stop();p.worker.join();}std::lock_guard lock(p.mutex);p.state=RfbState{};p.inputs.clear();p.pressed.clear();p.pointer_mask=0;p.scoped.reset();p.changed={};}
RfbState NativeRfb::state()const{
    std::lock_guard lock(impl_->mutex);auto hidden=[&]{return impl_->scoped&&impl_->scoped->revoked()&&(impl_->state.phase==RfbPhase::connecting||impl_->state.phase==RfbPhase::ready);};
    if(hidden())return RfbState{};auto result=impl_->state;if(hidden())return RfbState{};return result;
}
void NativeRfb::control(bool enabled){auto& p=*impl_;std::lock_guard lock(p.mutex);if(p.scoped)return;if(!enabled){p.release_control();return;}if(p.state.phase==RfbPhase::ready&&p.state.frame)p.state.control=true;}
void NativeRfb::release_inputs(){auto& p=*impl_;std::lock_guard lock(p.mutex);if(p.scoped)return;bool enabled=p.state.control;p.release_control();p.state.control=enabled;}
void NativeRfb::pointer(unsigned x,unsigned y,unsigned mask){
    auto& p=*impl_;std::lock_guard lock(p.mutex);if(p.scoped||!p.state.control||!p.state.frame||x>=p.state.width||y>=p.state.height||mask>31)return;
    auto message=rfb_pointer(x,y,mask);if(mask==p.pointer_mask&&!p.inputs.empty()&&p.inputs.back().size()==6&&p.inputs.back()[0]==5&&p.inputs.back()[1]==mask)p.inputs.back()=std::move(message);else p.enqueue(std::move(message));p.pointer_mask=mask;p.pointer_x=x;p.pointer_y=y;
}
void NativeRfb::key(std::uint32_t keysym,bool down){auto& p=*impl_;std::lock_guard lock(p.mutex);if(p.scoped||!p.state.control||!keysym)return;if(down){if(!p.pressed.insert(keysym).second)return;}else if(!p.pressed.erase(keysym))return;p.enqueue(rfb_key(keysym,down));}
}
