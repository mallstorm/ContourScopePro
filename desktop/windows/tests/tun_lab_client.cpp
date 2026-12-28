#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <string>
#include <cstdlib>
struct Wsa {WSADATA data{};Wsa(){if(WSAStartup(MAKEWORD(2,2),&data))throw 1;}~Wsa(){WSACleanup();}};
struct Socket {SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
int main(int argc,char** argv){
    try{
        if(argc!=3&&argc!=4&&argc!=5)return 2;const bool udp=argc==4&&std::string(argv[3])=="udp";if(argc==4&&!udp)return 2;
        // Only the fixed owned split-routing fixture may set an HTTP Host.
        const bool media=argc==5&&std::string(argv[3])=="--host"&&(std::string(argv[4])=="media.contour.test"||std::string(argv[4])=="dpi.contour.test"||std::string(argv[4])=="server.contour.test");if(argc==5&&!media)return 2;Wsa w;Socket s;
        const bool ipv6=std::string(argv[1]).find(':')!=std::string::npos;const int family=ipv6?AF_INET6:AF_INET;
        s.s=socket(family,udp?SOCK_DGRAM:SOCK_STREAM,udp?IPPROTO_UDP:IPPROTO_TCP);if(s.s==INVALID_SOCKET)return 2;
        unsigned long nonblock=1;if(ioctlsocket(s.s,FIONBIO,&nonblock))return 2;
        sockaddr_storage target{};int target_len=0;auto port=std::strtoul(argv[2],nullptr,10);if(!port||port>65535)return 2;
        if(ipv6){auto& a=*reinterpret_cast<sockaddr_in6*>(&target);a.sin6_family=AF_INET6;a.sin6_port=htons(static_cast<unsigned short>(port));if(inet_pton(AF_INET6,argv[1],&a.sin6_addr)!=1)return 2;target_len=sizeof(a);}
        else {auto& a=*reinterpret_cast<sockaddr_in*>(&target);a.sin_family=AF_INET;a.sin_port=htons(static_cast<unsigned short>(port));if(inet_pton(AF_INET,argv[1],&a.sin_addr)!=1)return 2;target_len=sizeof(a);}
        if(connect(s.s,reinterpret_cast<sockaddr*>(&target),target_len)==SOCKET_ERROR){
            if(WSAGetLastError()!=WSAEWOULDBLOCK)return 1;fd_set ready,errors;FD_ZERO(&ready);FD_ZERO(&errors);FD_SET(s.s,&ready);FD_SET(s.s,&errors);timeval timeout{5,0};
            if(select(0,nullptr,&ready,&errors,&timeout)<=0)return 1;int code=0,n=sizeof(code);if(getsockopt(s.s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&code),&n)||code)return 1;
        }
        nonblock=0;if(ioctlsocket(s.s,FIONBIO,&nonblock))return 2;DWORD ms=4000;setsockopt(s.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));setsockopt(s.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));
        if(udp){const std::string body="contour-udp-request";if(send(s.s,body.data(),static_cast<int>(body.size()),0)!=static_cast<int>(body.size()))return 1;char reply[256];const auto n=recv(s.s,reply,sizeof(reply),0);if(n>0&&std::string(reply,n)=="contour-udp-reply"){std::cout<<"PASS owned UDP TUN fixture\n";return 0;}return 1;}
        const std::string request=std::string("GET /fixture HTTP/1.1\r\nHost: ")+(media?argv[4]:"owned-test")+"\r\nConnection: close\r\n\r\n";std::size_t offset=0;
        while(offset<request.size()){auto n=send(s.s,request.data()+offset,static_cast<int>(request.size()-offset),0);if(n<=0)return 1;offset+=n;}
        std::string answer;char buffer[4096];while(answer.size()<16384){int n=recv(s.s,buffer,sizeof(buffer),0);if(n<=0)break;answer.append(buffer,n);if(answer.find("contour-tun-owned-fixture")!=std::string::npos&&answer.find("200 OK")!=std::string::npos){std::cout<<"PASS owned TUN fixture\n";return 0;}}
        return 1;
    }catch(...){return 2;}
}
