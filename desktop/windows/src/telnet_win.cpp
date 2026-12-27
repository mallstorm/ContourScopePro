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
std::string ConsoleClient::receive(std::stop_token stop,std::chrono::milliseconds timeout){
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
