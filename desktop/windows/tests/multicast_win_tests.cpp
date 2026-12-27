#include <winsock2.h>
#include <ws2tcpip.h>
#include "contour/lan_win.hpp"
#include <array>
#include <atomic>
#include <algorithm>
#include <iostream>
#include <thread>
#include <stdexcept>
using namespace contour;
int main(){
    WSADATA wd{};if(WSAStartup(MAKEWORD(2,2),&wd))return 1;
    struct Wsa{~Wsa(){WSACleanup();}} wsa;
    auto scopes=local_lan_scopes();if(scopes.empty()){std::cout<<"SKIP no private physical IPv4 adapter\n";return 77;}
    const auto scope=scopes.front();
    struct Socket{SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
    auto need=[](bool result,const char* message){if(!result)throw std::runtime_error(message);};
    try{
        Socket reservation;reservation.s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);need(reservation.s!=INVALID_SOCKET,"reserve socket");
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_ANY);
        need(bind(reservation.s,reinterpret_cast<sockaddr*>(&addr),sizeof addr)==0,"reserve port");int len=sizeof addr;need(getsockname(reservation.s,reinterpret_cast<sockaddr*>(&addr),&len)==0,"port");
        closesocket(reservation.s);reservation.s=INVALID_SOCKET;
        constexpr const char* group="239.255.77.77";auto ep=parse_multicast_url(std::string("udp://@")+group+":"+std::to_string(ntohs(addr.sin_port)));
        Socket sender;sender.s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);need(sender.s!=INVALID_SOCKET,"sender socket");
        DWORD ttl=0,loop=1;in_addr iface{};iface.s_addr=htonl(Subnet4::ip(scope.source));
        need(setsockopt(sender.s,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&iface),sizeof iface)==0,"fixture interface");
        need(setsockopt(sender.s,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof ttl)==0,"fixture TTL zero");
        need(setsockopt(sender.s,IPPROTO_IP,IP_MULTICAST_LOOP,reinterpret_cast<const char*>(&loop),sizeof loop)==0,"fixture local loop");
        sockaddr_in dest{};dest.sin_family=AF_INET;dest.sin_addr.s_addr=htonl(Subnet4::ip(group));dest.sin_port=htons(ep.port);
        std::array<unsigned char,188> transport{};transport.fill(255);transport[0]=0x47;transport[1]=0x1f;transport[2]=0xff;transport[3]=0x10;
        Socket reference;reference.s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);need(reference.s!=INVALID_SOCKET,"reference socket");
        sockaddr_in listen{};listen.sin_family=AF_INET;listen.sin_addr.s_addr=htonl(INADDR_ANY);listen.sin_port=dest.sin_port;
        need(bind(reference.s,reinterpret_cast<const sockaddr*>(&listen),sizeof(listen))==0,"reference bind");
        ip_mreq membership{};membership.imr_multiaddr=dest.sin_addr;membership.imr_interface=iface;
        need(setsockopt(reference.s,IPPROTO_IP,IP_ADD_MEMBERSHIP,reinterpret_cast<const char*>(&membership),sizeof membership)==0,"reference membership");
        setsockopt(reference.s,IPPROTO_IP,IP_MULTICAST_LOOP,reinterpret_cast<const char*>(&loop),sizeof loop);
        DWORD timeout=1200;need(setsockopt(reference.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof timeout)==0,"reference timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        need(sendto(sender.s,reinterpret_cast<const char*>(transport.data()),static_cast<int>(transport.size()),0,reinterpret_cast<sockaddr*>(&dest),sizeof dest)==transport.size(),"reference send");
        std::array<unsigned char,2048> ref{};
        auto reference_size=recv(reference.s,reinterpret_cast<char*>(ref.data()),static_cast<int>(ref.size()),0);
        closesocket(reference.s);reference.s=INVALID_SOCKET;
        if(reference_size!=transport.size()||!std::equal(transport.begin(),transport.end(),ref.begin())){std::cout<<"SKIP independent Winsock reference did not loop TTL0 multicast to local host\n";return 77;}
        std::atomic<unsigned> sent=0;
        std::jthread send([&](std::stop_token stop){std::this_thread::sleep_for(std::chrono::milliseconds(400));while(!stop.stop_requested()){
            if(sendto(sender.s,reinterpret_cast<const char*>(transport.data()),static_cast<int>(transport.size()),0,reinterpret_cast<sockaddr*>(&dest),sizeof dest)==transport.size())++sent;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }});
        auto result=diagnose_multicast(scope,{ep},"owned TTL0 fixture");send.request_stop();send.join();
        for(const auto& f:result.facts)std::cout<<f.stage<<" "<<f.state<<" "<<f.detail<<"\n";
        need(sent>0,"No synthetic datagram successfully sent");
        need(result.state==TaskState::completed,"multicast report failed");
        need(result.result=="multicast_ts","Reference passed but production multicast TS was not confirmed");
        std::stop_source cancel;cancel.request_stop();need(diagnose_multicast(scope,{ep},"owned",cancel.get_token()).state==TaskState::cancelled,"pre-cancel");
        std::cout<<"PASS native multicast group/interface and clear TS with TTL0 local synthetic packets\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
