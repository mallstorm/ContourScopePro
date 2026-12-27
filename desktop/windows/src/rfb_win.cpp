#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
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
    B response(16);ULONG out=0;ensure(BCryptEncrypt(key.h,const_cast<PUCHAR>(challenge.data()),16,nullptr,nullptr,0,response.data(),16,&out,0));if(out!=16)throw std::runtime_error("Некорректный DES ответ");
    // Destroy before zeroing caller-owned key object storage.
    BCryptDestroyKey(key.h);key.h=nullptr;return response;
}
class Wire{
    Sock sock_;std::stop_token stop_;
public:
    explicit Wire(std::stop_token stop):stop_(stop){if(sock_.h==INVALID_SOCKET)throw std::runtime_error("Не удалось создать VNC-сокет");u_long on=1;if(ioctlsocket(sock_.h,FIONBIO,&on))throw std::runtime_error("VNC сокет");}
    void check(){if(stop_.stop_requested())throw Cancel{};}
    void wait(bool writing,Clock::time_point deadline,const std::function<void()>& pump={}){
        for(;;){check();if(Clock::now()>=deadline)throw std::runtime_error("Тайм-аут VNC");if(pump)pump();
            fd_set ready{},err{};FD_ZERO(&ready);FD_ZERO(&err);FD_SET(sock_.h,&ready);FD_SET(sock_.h,&err);timeval timeout{0,100000};
            auto n=select(0,writing?nullptr:&ready,writing?&ready:nullptr,&err,&timeout);if(n<0||FD_ISSET(sock_.h,&err))throw std::runtime_error("Ошибка VNC соединения");if(n>0&&FD_ISSET(sock_.h,&ready))return;}
    }
    void connect(std::uint32_t host,unsigned short port){
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(host);a.sin_port=htons(port);
        if(::connect(sock_.h,reinterpret_cast<const sockaddr*>(&a),sizeof(a))==SOCKET_ERROR){
            if(WSAGetLastError()!=WSAEWOULDBLOCK)throw std::runtime_error("VNC TCP подключение отклонено");
            wait(true,Clock::now()+std::chrono::seconds(5));int error=0,size=sizeof(error);if(getsockopt(sock_.h,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&size)||error)throw std::runtime_error("VNC TCP подключение не подтверждено");
        }
    }
    void send(std::span<const std::uint8_t> bytes){
        auto until=Clock::now()+std::chrono::seconds(5);std::size_t offset=0;
        while(offset<bytes.size()){wait(true,until);auto n=::send(sock_.h,reinterpret_cast<const char*>(bytes.data()+offset),static_cast<int>(std::min<std::size_t>(bytes.size()-offset,65536)),0);if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0)throw std::runtime_error("VNC отправка прервана");offset+=n;}
    }
    B read(std::size_t count,Clock::time_point until,const std::function<void()>& pump={}){
        if(count>rfb_frame_limit*4)throw std::runtime_error("VNC: превышен лимит данных");B data(count);std::size_t pos=0;
        while(pos<count){wait(false,until,pump);auto n=recv(sock_.h,reinterpret_cast<char*>(data.data()+pos),static_cast<int>(std::min<std::size_t>(count-pos,65536)),0);if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0)throw std::runtime_error("VNC сервер закрыл соединение");pos+=n;}return data;
    }
};
}
struct NativeRfb::Impl {
    mutable std::mutex mutex;RfbState state;std::deque<B> inputs;std::set<std::uint32_t> pressed;unsigned pointer_mask=0,pointer_x=0,pointer_y=0;
    std::jthread worker;std::function<void()> changed;
    void notify(){if(changed)changed();}
    void publish(RfbState next){{std::lock_guard lock(mutex);if(state.control&&(!next.frame||next.phase!=RfbPhase::ready))release_control();next.control=state.control&&next.phase==RfbPhase::ready&&next.frame!=nullptr;state=std::move(next);}notify();}
    void set_status(RfbPhase phase,std::string message){RfbState next;next.phase=phase;next.note=std::move(message);publish(std::move(next));}
    void enqueue(B b){if(inputs.size()>=512){if(worker.joinable())worker.request_stop();return;}inputs.push_back(std::move(b));}
    void release_control(){
        for(auto key:pressed)enqueue(rfb_key(key,false));pressed.clear();if(pointer_mask)enqueue(rfb_pointer(pointer_x,pointer_y,0));pointer_mask=0;state.control=false;
    }
    void run(std::stop_token stop,std::uint32_t host,unsigned short port,std::string password){
        Wipe wipe{password};try{
            Wsa w;Wire wire(stop);wire.connect(host,port);auto handshake=Clock::now()+std::chrono::seconds(20);
            auto banner=wire.read(12,handshake);auto version=rfb_version(std::string_view(reinterpret_cast<const char*>(banner.data()),banner.size()));auto minor=rfb_minor(version);wire.send({reinterpret_cast<const std::uint8_t*>(version.data()),version.size()});
            unsigned security=0;
            if(minor==3)security=u32(wire.read(4,handshake));
            else {auto count=wire.read(1,handshake)[0];if(!count)throw std::runtime_error("VNC сервер отказал в выборе протокола безопасности");
                auto options=wire.read(count,handshake);security=password.empty()?1:2;if(std::find(options.begin(),options.end(),security)==options.end())throw std::runtime_error(password.empty()?"Сервер требует пароль или неподдерживаемую защиту":"Сервер не предлагает парольную VNC-аутентификацию");
                wire.send(B{static_cast<std::uint8_t>(security)});
            }
            if(security!=1&&security!=2)throw std::runtime_error("Неподдерживаемый режим безопасности VNC");
            if((security==1&&!password.empty())||(security==2&&password.empty()))throw std::runtime_error("Режим безопасности VNC не совпадает с выбранным");
            if(security==2){auto challenge=wire.read(16,handshake);auto response=des_response(challenge,password);wire.send(response);SecureZeroMemory(response.data(),response.size());}
            if(security==2||minor>=8){if(u32(wire.read(4,handshake))!=0)throw std::runtime_error("VNC аутентификация отклонена");}
            if(!password.empty())SecureZeroMemory(password.data(),password.size());password.clear();
            wire.send(B{1}); // shared session, do not disconnect other clients
            auto init=wire.read(24,handshake);RfbFrame frame;frame.resize(u16(init),u16(init,2));auto length=u32(init,20);if(length>4096)throw std::runtime_error("Слишком длинное имя VNC");
            auto name_bytes=wire.read(length,handshake);std::string name;for(auto c:name_bytes){name+=c>=32&&c<127?static_cast<char>(c):'?';if(name.size()>=120)break;}
            wire.send(rfb_pixel_format());wire.send(rfb_encodings());wire.send(rfb_update_request(frame.width,frame.height,false));
            RfbState ready;ready.phase=RfbPhase::ready;ready.note="Подключено; ожидаются пиксели";ready.name=name;ready.width=frame.width;ready.height=frame.height;publish(ready);
            auto pump=[&]{std::deque<B> work;{std::lock_guard lock(mutex);work.swap(inputs);}for(auto& message:work)wire.send(message);};
            for(;;){
                auto type=wire.read(1,Clock::time_point::max(),pump)[0];auto until=Clock::now()+std::chrono::seconds(20);
                if(type==0){
                    auto header=wire.read(3,until,pump);auto count=u16(header,1);if(count>2048)throw std::runtime_error("Слишком много VNC прямоугольников");std::uint64_t payload=0;bool resized=false;
                    for(unsigned i=0;i<count;++i){auto rect=rfb_rect(wire.read(12,until,pump));
                        if(rect.encoding==0){
                            if(!rect.width||!rect.height||rect.x>=frame.width||rect.y>=frame.height||rect.width>frame.width-rect.x||rect.height>frame.height-rect.y)throw std::runtime_error("Прямоугольник за пределами VNC экрана");
                            auto bytes=std::uint64_t(rect.width)*rect.height*4;if(bytes>rfb_frame_limit*4||payload+bytes>64ull*1024*1024)throw std::runtime_error("Превышен лимит кадра VNC");
                            payload+=bytes;frame.raw(rect,wire.read(static_cast<std::size_t>(bytes),until,pump));
                        }else if(rect.encoding==1){auto source=wire.read(4,until,pump);frame.copy(rect,u16(source),u16(source,2));}
                        else if(rect.encoding==-223){if(i+1!=count)throw std::runtime_error("DesktopSize не последним");frame.resize(rect.width,rect.height);resized=true;}
                        else throw std::runtime_error("Неподдерживаемое кодирование VNC");
                    }
                    ready.width=frame.width;ready.height=frame.height;ready.note=frame.has_pixels?"Получены пиксели RFB":"Размер изменился; ожидание пикселей";ready.frame=frame.has_pixels?std::make_shared<RfbFrame>(frame):nullptr;publish(ready);
                    // Bound update rate, but keep input responsive while waiting.
                    auto next=Clock::now()+std::chrono::milliseconds(80);while(Clock::now()<next){wire.check();pump();std::this_thread::sleep_for(std::chrono::milliseconds(10));}
                    wire.send(rfb_update_request(frame.width,frame.height,frame.has_pixels&&!resized));
                }else if(type==2){/* remote bell, no automatic action */}
                else if(type==3){auto header=wire.read(7,until,pump);auto count=u32(header,3);if(count>65536)throw std::runtime_error("VNC clipboard превышает лимит");wire.read(count,until,pump);/* no clipboard access */}
                else throw std::runtime_error("Неподдерживаемое сообщение VNC");
            }
        }catch(const Cancel&){set_status(RfbPhase::off,"Отключено");}
        catch(const std::exception& e){set_status(stop.stop_requested()?RfbPhase::off:RfbPhase::error,stop.stop_requested()?"Отключено":e.what());}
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
void NativeRfb::stop(){auto& p=*impl_;if(p.worker.joinable()){p.worker.request_stop();p.worker.join();}std::lock_guard lock(p.mutex);p.state=RfbState{};p.inputs.clear();p.pressed.clear();p.pointer_mask=0;}
RfbState NativeRfb::state()const{std::lock_guard lock(impl_->mutex);return impl_->state;}
void NativeRfb::control(bool enabled){auto& p=*impl_;std::lock_guard lock(p.mutex);if(!enabled){p.release_control();return;}if(p.state.phase==RfbPhase::ready&&p.state.frame)p.state.control=true;}
void NativeRfb::release_inputs(){auto& p=*impl_;std::lock_guard lock(p.mutex);bool enabled=p.state.control;p.release_control();p.state.control=enabled;}
void NativeRfb::pointer(unsigned x,unsigned y,unsigned mask){
    auto& p=*impl_;std::lock_guard lock(p.mutex);if(!p.state.control||!p.state.frame||x>=p.state.width||y>=p.state.height||mask>31)return;
    auto message=rfb_pointer(x,y,mask);if(mask==p.pointer_mask&&!p.inputs.empty()&&p.inputs.back().size()==6&&p.inputs.back()[0]==5&&p.inputs.back()[1]==mask)p.inputs.back()=std::move(message);else p.enqueue(std::move(message));p.pointer_mask=mask;p.pointer_x=x;p.pointer_y=y;
}
void NativeRfb::key(std::uint32_t keysym,bool down){auto& p=*impl_;std::lock_guard lock(p.mutex);if(!p.state.control||!keysym)return;if(down){if(!p.pressed.insert(keysym).second)return;}else if(!p.pressed.erase(keysym))return;p.enqueue(rfb_key(keysym,down));}
}
