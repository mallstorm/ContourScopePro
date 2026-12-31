#include <windows.h>
#include "contour/telnet_win.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
namespace contour {
namespace{
constexpr std::uint64_t max_session_rx=4ull*1024*1024;
constexpr std::size_t max_text=65536;
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());s.clear();}
struct Wipe{std::string& text;~Wipe(){wipe(text);}};
struct ByteWipe{telnet::Bytes& text;~ByteWipe(){if(!text.empty())SecureZeroMemory(text.data(),text.size());}};
}
ConsoleClient::ConsoleClient(std::string host,unsigned short port,bool tls,ConsoleKind kind,std::stop_token stop):stream_(std::move(host),port,tls,stop),kind_(kind){}
namespace {
std::shared_ptr<RawStreamScopeLease> exact_scope(const std::shared_ptr<RawStreamScopeLease>& lease,const std::string& host,unsigned short port){
    if(!lease||!lease->matches_endpoint(host,port))throw std::invalid_argument("Telnet: неверный выбранный адрес/порт");
    return lease;
}
struct RxWipe {std::array<std::uint8_t,4096>& bytes;~RxWipe(){SecureZeroMemory(bytes.data(),bytes.size());}};
}
ConsoleClient::ConsoleClient(std::string host,unsigned short port,bool tls,std::shared_ptr<RawStreamScopeLease> scope,std::stop_token stop):
    stream_(exact_scope(scope,host,port),tls,stop),kind_(ConsoleKind::telnet),scope_(std::move(scope)),scoped_stop_(stop){}
ConsoleClient::~ConsoleClient(){if(scope_)clear_scoped();}
void ConsoleClient::clear_scoped() noexcept {scope_->revoke();decoder_.clear();display_.clear();}
bool ConsoleClient::scoped_current() noexcept {
    if(scope_&&!scoped_stop_.stop_requested()&&stream_.scoped_current())return true;
    if(scope_)clear_scoped();return false;
}
void ConsoleClient::require_current(std::stop_token stop){
    if(stop!=scoped_stop_)throw std::invalid_argument("Telnet: неверный токен сеанса");
    if(!scoped_current()){clear_scoped();throw std::runtime_error("Telnet: разрешение сеанса отозвано");}
}
std::string ConsoleClient::receive(std::stop_token stop,std::chrono::milliseconds timeout){
    if(scope_){
        if(stop!=scoped_stop_)throw std::invalid_argument("Telnet: неверный токен сеанса");
        try{
            require_current(stop);
            std::array<std::uint8_t,4096> b{};RxWipe wipe_rx{b};
            auto n=stream_.receive(b,stop,timeout);require_current(stop);
            if(!n)return {};
            received_+=n;if(received_>max_session_rx)throw std::runtime_error("Консоль: предел 4 МиБ на сеанс");
            auto decoded=decoder_.feed(std::span(b.data(),n),true);ByteWipe wipe_text{decoded.text},wipe_reply{decoded.replies};
            require_current(stop);
            if(!decoded.replies.empty()){stream_.send(decoded.replies,stop);require_current(stop);}
            auto result=display_.feed(decoded.text,true);
            try{require_current(stop);}catch(...){wipe(result);throw;}
            return result;
        }catch(...){clear_scoped();throw;}
    }
    std::array<std::uint8_t,4096> b{};
    auto n=stream_.receive(b,stop,timeout);
    if(!n)return {};
    received_+=n;if(received_>max_session_rx)throw std::runtime_error("Консоль: предел 4 МиБ на сеанс");
    if(kind_==ConsoleKind::raw)return display_.feed(std::span(b.data(),n));
    auto decoded=decoder_.feed(std::span(b.data(),n));
    if(!decoded.replies.empty())stream_.send(decoded.replies,stop);
    return display_.feed(decoded.text);
}
void ConsoleClient::send_line(std::string_view text,std::stop_token stop){
    if(scope_){
        require_current(stop);
        auto data=telnet::line(text);ByteWipe guard{data};
        try{require_current(stop);stream_.send(data,stop);require_current(stop);}catch(...){clear_scoped();throw;}
        return;
    }
    auto data=telnet::line(text);ByteWipe guard{data};
    if(kind_==ConsoleKind::raw){
        // A raw text TCP session does not apply Telnet IAC escaping.
        data.assign(text.begin(),text.end());data.push_back(13);data.push_back(10);
    }
    stream_.send(data,stop);
}
NativeConsole::~NativeConsole(){stop();}
ConsoleState NativeConsole::state()const{std::lock_guard lock(mutex_);return state_;}
void NativeConsole::phase(ConsoleState::Phase p,std::string note){
    std::function<void()> cb;{std::lock_guard lock(mutex_);state_.phase=p;state_.note=std::move(note);cb=notify_;}if(cb)cb();
}
void NativeConsole::append(std::string text){
    if(text.empty())return;
    std::function<void()> cb;{std::lock_guard lock(mutex_);state_.text+=text;
        if(state_.text.size()>max_text){auto offset=state_.text.size()-max_text;while(offset<state_.text.size()&&(static_cast<unsigned char>(state_.text[offset])&0xc0)==0x80)++offset;state_.text.erase(0,offset);}
        cb=notify_;}if(cb)cb();
}
void NativeConsole::start(std::string host,unsigned short port,bool tls,ConsoleKind kind,std::function<void()> notify){
    stop();{std::lock_guard lock(mutex_);state_={ConsoleState::Phase::connecting,"Подключение…",{}};notify_=std::move(notify);}
    worker_=std::jthread([this,h=std::move(host),port,tls,kind](std::stop_token stop){
        try{
            ConsoleClient client(h,port,tls,kind,stop);
            phase(ConsoleState::Phase::connected,tls?"Подключено · TLS":"Подключено · без шифрования");
            while(!stop.stop_requested()){
                std::string line;bool send=false;{std::lock_guard lock(mutex_);if(!queue_.empty()){line=std::move(queue_.front());queue_.pop_front();send=true;}}
                Wipe guard{line};if(send)client.send_line(line,stop);
                auto output=client.receive(stop,std::chrono::milliseconds(100));if(!output.empty())append(std::move(output));
            }
            phase(ConsoleState::Phase::off,"Отключено");
        }catch(const std::exception& e){phase(stop.stop_requested()?ConsoleState::Phase::off:ConsoleState::Phase::failed,stop.stop_requested()?"Отключено":e.what());}
    });
}
bool NativeConsole::send(std::string line){
    try{auto wire=telnet::line(line);ByteWipe guard{wire};}catch(...){wipe(line);return false;}
    std::lock_guard lock(mutex_);
    if(state_.phase!=ConsoleState::Phase::connected||queue_.size()>=16){wipe(line);return false;}
    queue_.push_back(std::move(line));return true;
}
void NativeConsole::stop(){
    {std::lock_guard lock(mutex_);notify_={};for(auto& line:queue_)wipe(line);queue_.clear();}
    if(worker_.joinable()){worker_.request_stop();worker_.join();}
    {std::lock_guard lock(mutex_);state_.phase=ConsoleState::Phase::off;state_.note="Отключено";wipe(state_.text);}
}
}
