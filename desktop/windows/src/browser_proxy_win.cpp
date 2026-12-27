#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <objbase.h>
#include "contour/browser_proxy_win.hpp"
#include "contour/tunnel_plan.hpp"
#include "contour/platform.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>
namespace contour {
namespace {
struct Socket {SOCKET value=INVALID_SOCKET;Socket()=default;explicit Socket(SOCKET s):value(s){}~Socket(){if(value!=INVALID_SOCKET)closesocket(value);}Socket(const Socket&)=delete;Socket& operator=(const Socket&)=delete;};
struct Winsock{Winsock(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock not available");}~Winsock(){WSACleanup();}};
DWORD listener_pid(unsigned short port){
    DWORD size=0;GetExtendedTcpTable(nullptr,&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);
    if(!size||size>8*1024*1024)return 0;std::vector<unsigned char> bytes(size);
    if(GetExtendedTcpTable(bytes.data(),&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return 0;
    auto t=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(bytes.data());DWORD pid=0;
    for(DWORD i=0;i<t->dwNumEntries;++i){auto& r=t->table[i];if(r.dwLocalAddr==htonl(INADDR_LOOPBACK)&&ntohs(static_cast<unsigned short>(r.dwLocalPort))==port){if(pid&&pid!=r.dwOwningPid)return 0;pid=r.dwOwningPid;}}return pid;
}
void timeout(SOCKET s,DWORD ms=2000){setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));}
bool receive(SOCKET s,void* data,std::size_t length){
    auto b=static_cast<char*>(data);
    while(length){int n=recv(s,b,static_cast<int>(length),0);if(n<=0)return false;b+=n;length-=n;}return true;
}
bool send_all(SOCKET s,const void* data,std::size_t length){
    auto b=static_cast<const char*>(data);
    while(length){int n=send(s,b,static_cast<int>(length),0);if(n<=0)return false;b+=n;length-=n;}return true;
}
bool reply(SOCKET s,unsigned char code){const std::array<unsigned char,10> value{5,code,0,1,0,0,0,0,0,0};return send_all(s,value.data(),value.size());}
bool loop_connect(Socket& socket,unsigned short port){
    socket.value=::socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(socket.value==INVALID_SOCKET)return false;
    u_long enabled=1;if(ioctlsocket(socket.value,FIONBIO,&enabled))return false;
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
    if(connect(socket.value,reinterpret_cast<sockaddr*>(&a),sizeof(a))){
        if(WSAGetLastError()!=WSAEWOULDBLOCK)return false;
        fd_set write;FD_ZERO(&write);FD_SET(socket.value,&write);timeval tv{1,0};
        if(select(0,nullptr,&write,nullptr,&tv)<=0)return false;
        int error=0,n=sizeof(error);if(getsockopt(socket.value,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&n)||error)return false;
    }
    enabled=0;if(ioctlsocket(socket.value,FIONBIO,&enabled))return false;timeout(socket.value);return true;
}
bool upstream_connect(Socket& upstream,unsigned short port,DWORD owner,const std::string& host,unsigned short target){
    if(!owner||listener_pid(port)!=owner||!loop_connect(upstream,port)||listener_pid(port)!=owner)return false;
    const unsigned char hello[]={5,1,0};std::array<unsigned char,2> ok{};
    if(!send_all(upstream.value,hello,sizeof(hello))||!receive(upstream.value,ok.data(),ok.size())||ok[0]!=5||ok[1]!=0)return false;
    std::vector<unsigned char> request{5,1,0,3,static_cast<unsigned char>(host.size())};
    request.insert(request.end(),host.begin(),host.end());request.push_back(static_cast<unsigned char>(target>>8));request.push_back(static_cast<unsigned char>(target&255));
    std::array<unsigned char,4> response{};
    if(!send_all(upstream.value,request.data(),request.size())||!receive(upstream.value,response.data(),response.size())||response[0]!=5||response[1]!=0)return false;
    std::size_t rest=0;if(response[3]==1)rest=6;else if(response[3]==4)rest=18;else if(response[3]==3){unsigned char n=0;if(!receive(upstream.value,&n,1))return false;rest=static_cast<std::size_t>(n)+2;}else return false;
    std::array<unsigned char,257> unused{};return receive(upstream.value,unused.data(),rest);
}
void relay(SOCKET a,SOCKET b,std::stop_token stop){
    bool ar=true,br=true;auto last=std::chrono::steady_clock::now();std::array<char,16384> buffer{};
    while(!stop.stop_requested()&&(ar||br)&&std::chrono::steady_clock::now()-last<std::chrono::minutes(2)){
        fd_set read;FD_ZERO(&read);if(ar)FD_SET(a,&read);if(br)FD_SET(b,&read);timeval tv{0,100000};
        auto n=select(0,&read,nullptr,nullptr,&tv);if(n<0)return;if(!n)continue;
        if(ar&&FD_ISSET(a,&read)){int received=recv(a,buffer.data(),static_cast<int>(buffer.size()),0);if(received<0)return;if(received==0){ar=false;shutdown(b,SD_SEND);}else{if(!send_all(b,buffer.data(),static_cast<std::size_t>(received)))return;last=std::chrono::steady_clock::now();}}
        if(br&&FD_ISSET(b,&read)){int received=recv(b,buffer.data(),static_cast<int>(buffer.size()),0);if(received<0)return;if(received==0){br=false;shutdown(a,SD_SEND);}else{if(!send_all(a,buffer.data(),static_cast<std::size_t>(received)))return;last=std::chrono::steady_clock::now();}}
    }
}
std::string random_label(){
    GUID guid{};wchar_t value[40]{};if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,value,40))throw std::runtime_error("Browser probe identity");
    auto s=utf8(std::wstring(value));s.erase(std::remove_if(s.begin(),s.end(),[](char c){return c=='{'||c=='}'||c=='-';}),s.end());
    // A DNS hostname is case-insensitive and the WebView normalizes its host to lowercase.
    // Windows StringFromGUID2 emits uppercase hex; canonicalize before using as the challenge.
    std::transform(s.begin(),s.end(),s.begin(),[](char c){return c>='A'&&c<='F'?static_cast<char>(c-'A'+'a'):c;});return s;
}
}
bool browser_private_host_allowed(BrowserMode mode,const std::string& raw){
    if(mode==BrowserMode::web)return true;
    try{
        auto host=normalize_route_domain(raw);
        if(host.ends_with(".localhost")||host.ends_with(".local")||host.ends_with(".internal")||host.ends_with(".invalid")||host.ends_with(".test")||host.ends_with(".home.arpa"))return false;
        if(mode==BrowserMode::i2p)return host.ends_with(".i2p");
        if(host.ends_with(".onion")){auto name=host.substr(0,host.size()-6);auto sep=name.rfind('.');if(sep!=std::string::npos)name=name.substr(sep+1);return name.size()==56&&std::all_of(name.begin(),name.end(),[](char c){return (c>='a'&&c<='z')||(c>='2'&&c<='7');});}
        return !host.ends_with(".i2p");
    }catch(...){return false;}
}
struct BrowserProxyBridge::Impl{
    std::unique_ptr<Winsock> winsock;Socket listener;std::jthread acceptor;
    BrowserMode mode=BrowserMode::tor;unsigned short upstream=0,local=0;DWORD owner=0;std::string challenge,title;
    std::atomic_bool observed{false},healthy{false};
    std::atomic_uint accepted{0},greetings{0},requests{0},challenge_port{0},http_requests{0},address_kind{0},forward_attempts{0},forward_success{0},forward_port{0};
    void serve(SOCKET raw,std::stop_token stop){
        Socket socket(raw);accepted.fetch_add(1);timeout(raw,1500);unsigned char greeting[2]{};
        if(!receive(raw,greeting,2)||greeting[0]!=5||!greeting[1])return;
        std::array<unsigned char,255> methods{};if(!receive(raw,methods.data(),greeting[1]))return;
        const bool accepts=std::find(methods.begin(),methods.begin()+greeting[1],0)!=methods.begin()+greeting[1];
        const unsigned char response[]={5,static_cast<unsigned char>(accepts?0:255)};if(!send_all(raw,response,2)||!accepts)return;
        greetings.fetch_add(1);unsigned char req[4]{};if(!receive(raw,req,4))return;requests.fetch_add(1);address_kind.store(req[3]);
        if(req[0]!=5||req[1]!=1||req[2]!=0||req[3]!=3){reply(raw,7);return;}
        unsigned char n=0;if(!receive(raw,&n,1)||n==0||n>253){reply(raw,8);return;}
        std::string host(n,0);unsigned char dest[2]{};
        if(!receive(raw,host.data(),n)||!receive(raw,dest,2))return;
        auto port=static_cast<unsigned short>((dest[0]<<8)|dest[1]);
        if(host==challenge)challenge_port.store(port);
        if(host==challenge&&port==80){
            if(!reply(raw,0))return;std::string request;std::array<char,1024> data{};
            while(request.size()<8192&&!stop.stop_requested()){int count=recv(raw,data.data(),static_cast<int>(data.size()),0);if(count<=0)return;request.append(data.data(),count);if(request.find("\r\n\r\n")!=std::string::npos)break;}
            if(!request.starts_with("GET /")||request.find("\r\n\r\n")==std::string::npos)return;
            http_requests.fetch_add(1);
            auto html="<html><head><title>"+title+"</title></head><body>Contour proxy verification</body></html>";
            auto packet="HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "+std::to_string(html.size())+"\r\n\r\n"+html;
            if(send_all(raw,packet.data(),packet.size()))observed=true;return;
        }
        if(!port||!browser_private_host_allowed(mode,host)){reply(raw,2);return;}
        auto normalized=normalize_route_domain(host);Socket target;forward_attempts.fetch_add(1);forward_port.store(port);
        if(!upstream_connect(target,upstream,owner,normalized,port)){reply(raw,1);return;}
        forward_success.fetch_add(1);if(!reply(raw,0))return;relay(raw,target.value,stop);
    }
    void start(BrowserMode m,unsigned short selected){
        stop();mode=m;if(mode==BrowserMode::web||!selected)throw std::runtime_error("Private browser requires a local SOCKS gateway");
        winsock=std::make_unique<Winsock>();upstream=selected;owner=listener_pid(upstream);if(!owner)throw std::runtime_error("Private browser gateway listener unavailable");
        auto random=random_label();challenge="probe-"+random+".contour.invalid";title="Contour proxy "+random;observed=false;accepted=0;greetings=0;requests=0;challenge_port=0;http_requests=0;address_kind=0;forward_attempts=0;forward_success=0;forward_port=0;
        listener.value=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener.value==INVALID_SOCKET)throw std::runtime_error("Browser loopback socket");
        BOOL exclusive=TRUE;setsockopt(listener.value,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive));
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        if(bind(listener.value,reinterpret_cast<sockaddr*>(&address),sizeof(address))||listen(listener.value,16))throw std::runtime_error("Browser loopback bind");
        int size=sizeof(address);if(getsockname(listener.value,reinterpret_cast<sockaddr*>(&address),&size))throw std::runtime_error("Browser loopback port");
        local=ntohs(address.sin_port);healthy=true;
        acceptor=std::jthread([this](std::stop_token stop){
            struct Worker{std::shared_ptr<std::atomic_bool> done;std::jthread thread;};
            std::vector<Worker> workers;
            try{while(!stop.stop_requested()&&listener_pid(upstream)==owner){
                workers.erase(std::remove_if(workers.begin(),workers.end(),[](const auto& w){return w.done->load();}),workers.end());
                fd_set ready;FD_ZERO(&ready);FD_SET(listener.value,&ready);timeval tv{0,100000};
                if(select(0,&ready,nullptr,nullptr,&tv)<=0)continue;
                SOCKET s=accept(listener.value,nullptr,nullptr);if(s==INVALID_SOCKET)continue;
                if(workers.size()>=16){closesocket(s);continue;}
                std::shared_ptr<std::atomic_bool> done;std::jthread worker;
                try{done=std::make_shared<std::atomic_bool>(false);worker=std::jthread([this,s,done](std::stop_token child){try{serve(s,child);}catch(...){}*done=true;});}
                catch(...){closesocket(s);throw;}
                workers.push_back({std::move(done),std::move(worker)});
            }}catch(...){}
            healthy=false;for(auto& w:workers)w.thread.request_stop();for(auto& w:workers)w.thread.join();
        });
    }
    void stop()noexcept{
        if(acceptor.joinable()){acceptor.request_stop();acceptor.join();}
        if(listener.value!=INVALID_SOCKET){closesocket(listener.value);listener.value=INVALID_SOCKET;}winsock.reset();owner=0;upstream=local=0;healthy=false;observed=false;
    }
};
BrowserProxyBridge::BrowserProxyBridge():p_(std::make_unique<Impl>()){}
BrowserProxyBridge::~BrowserProxyBridge(){stop();}
void BrowserProxyBridge::start(BrowserMode mode,unsigned short upstream){try{p_->start(mode,upstream);}catch(...){p_->stop();throw;}}
void BrowserProxyBridge::stop()noexcept{p_->stop();}
bool BrowserProxyBridge::alive()const{return p_->healthy.load();}
unsigned short BrowserProxyBridge::port()const{return p_->healthy?p_->local:0;}
std::string BrowserProxyBridge::probe_host()const{return p_->challenge;}
std::string BrowserProxyBridge::probe_title()const{return p_->title;}
bool BrowserProxyBridge::probe_observed()const{return p_->observed.load();}
std::string BrowserProxyBridge::probe_diagnostics()const{return "TCP "+std::to_string(p_->accepted.load())+", greeting "+std::to_string(p_->greetings.load())+", request "+std::to_string(p_->requests.load())+", kind "+std::to_string(p_->address_kind.load())+", challenge-port "+std::to_string(p_->challenge_port.load())+", HTTP "+std::to_string(p_->http_requests.load())+", response "+(p_->observed.load()?"yes":"no")+", forward "+std::to_string(p_->forward_attempts.load())+"/"+std::to_string(p_->forward_success.load())+", target-port "+std::to_string(p_->forward_port.load());}
}
