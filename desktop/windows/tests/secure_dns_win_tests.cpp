#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "contour/dns_health.hpp"
#include "contour/dns_availability.hpp"
#include "contour/gateway_win.hpp"
#include <thread>
#include <chrono>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
void need(bool yes,const char* msg){if(!yes)throw std::runtime_error(msg);}
void bridge_scope_test(SecureDnsEndpoint endpoint){
    WSADATA w{};need(WSAStartup(MAKEWORD(2,2),&w)==0,"bridge scope Winsock");struct Wsa{~Wsa(){WSACleanup();}} cleanup;
    endpoint.pinned_peer=endpoint.host;NativeGateway gateway;gateway.start_dns_route(bundled_xray(),endpoint,{"contour-ci.example.com"},true);
    for(int i=0;i<100&&gateway.poll()==GatewayPhase::starting;++i)std::this_thread::sleep_for(std::chrono::milliseconds(50));
    need(gateway.poll()==GatewayPhase::listening,"scoped native DNS bridge listener");auto handle=gateway.owned_dns_process();need(bool(handle),"owned bridge process");
    auto query=[&](const std::string& name,unsigned short type,bool permitted){
        struct Socket{SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}} client;need(client.s!=INVALID_SOCKET,"bridge scope socket");DWORD timeout=8000;setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(gateway.port());need(connect(client.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0,"bridge scope connect");
        auto q=dns_wire_query(name,type==28?28:1);if(type!=1&&type!=28){q[q.size()-4]=static_cast<char>(type>>8);q[q.size()-3]=static_cast<char>(type&255);}
        std::string frame;frame+=static_cast<char>(q.size()>>8);frame+=static_cast<char>(q.size()&255);frame+=q;size_t n=0;while(n<frame.size()){int got=send(client.s,frame.data()+n,static_cast<int>(frame.size()-n),0);need(got>0,"scope wire send");n+=got;}
        auto read=[&](size_t size){std::string data(size,'\0');size_t at=0;while(at<size){int r=recv(client.s,data.data()+at,static_cast<int>(size-at),0);if(r<=0)return std::string{};at+=r;}return data;};
        auto len=read(2);if(len.empty()){need(!permitted,"Allowed scoped DNS query dropped");return;}
        auto body=read((static_cast<unsigned char>(len[0])<<8)|static_cast<unsigned char>(len[1]));need(body.size()>=12,"Malformed scope reply");
        if(permitted){auto a=dns_wire_answer(q,body);need(a.rcode==0&&a.values==std::vector<std::string>{"127.0.0.1"},"Allowed exact scoped A response");}
        else need(body[6]==0&&body[7]==0,"Disallowed bridge query produced answer");
    };
    query("other.example.com",1,false);query("notcontour-ci.example.com",1,false);query("contour-ci.example.com",65,false);query("contour-ci.example.com",1,true);query("child.contour-ci.example.com",1,true);
    gateway.stop();need(WaitForSingleObject(handle.get(),5000)==WAIT_OBJECT_0,"Scoped DNS child exit not confirmed");
}
void gateway_test(const SecureDnsEndpoint& endpoint,unsigned short target_port,bool allowed){
    WSADATA w{};need(WSAStartup(MAKEWORD(2,2),&w)==0,"fixture Winsock");struct Wsa{~Wsa(){WSACleanup();}} cleanup;
    NativeSmartDnsGateway gateway;gateway.start_secure_fixture(endpoint,target_port);
    for(int i=0;i<100&&gateway.poll()==SmartDnsGatewayPhase::starting;++i)std::this_thread::sleep_for(std::chrono::milliseconds(30));
    need(gateway.poll()==SmartDnsGatewayPhase::listening,"secure gateway listener");
    auto binding=gateway.probe_binding();need(binding&&binding->valid(),"owned gateway binding");
    struct Socket{SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}} client;
    need(client.s!=INVALID_SOCKET,"fixture socket");
    DWORD timeout=55000;setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(gateway.port());
    need(connect(client.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0,"fixture connect");
    auto send_all=[&](std::string data){size_t n=0;while(n<data.size()){int got=send(client.s,data.data()+n,static_cast<int>(data.size()-n),0);need(got>0,"fixture send");n+=got;}};
    auto read_exact=[&](size_t n){std::string data(n,'\0');size_t p=0;while(p<n){int got=recv(client.s,data.data()+p,static_cast<int>(n-p),0);need(got>0,"fixture recv");p+=got;}return data;};
    send_all(std::string("\x05\x01\x02",3));need(read_exact(2)==std::string("\x05\x02",2),"SOCKS auth required");
    auto user=gateway.user(),pass=gateway.password();std::string auth(1,1);auth+=static_cast<char>(user.size());auth+=user;auth+=static_cast<char>(pass.size());auth+=pass;send_all(auth);need(read_exact(2)==std::string("\x01\x00",2),"SOCKS auth");
    const std::string host="contour-ci.example.com";std::string request("\x05\x01\x00\x03",4);request+=static_cast<char>(host.size());request+=host;request+=static_cast<char>(target_port>>8);request+=static_cast<char>(target_port&255);send_all(request);
    auto response=read_exact(10);need(response[0]==5&&(allowed?response[1]==0:response[1]==4),"selected secure DNS gateway reply");
    if(allowed){send_all("GET /owned HTTP/1.0\r\nHost: contour-ci.example.com\r\n\r\n");std::string body;char buffer[1024];for(;;){int n=recv(client.s,buffer,sizeof(buffer),0);if(n==0)break;need(n>0,"owned HTTP reply");body.append(buffer,n);need(body.size()<16384,"owned response limit");}need(body.find("owned-secure-dns")!=std::string::npos,"actual target HTTP marker");}
    gateway.stop();need(!binding->valid()&&gateway.poll()==SmartDnsGatewayPhase::off,"owned listener stopped and lease invalidated");
}
}
int main(int argc,char** argv){try{
    if(argc!=4&&argc!=5)throw std::runtime_error("transport, endpoint, expectation required");
    const std::string transport=argv[1],expect=argv[3];if(transport!="dot"&&transport!="doq")throw std::runtime_error("unknown transport");
    auto endpoint=parse_secure_dns_endpoint(argv[2],transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq,false);
    if(transport=="dot"&&(expect=="custom-strict"||expect=="custom-strict-reject")){
        auto strict=parse_custom_dns_endpoint(argv[2],"dot",false);auto missing=probe_secure_dns(strict,"contour-owned-dns.test",1);need(missing.state==DnsHealthState::transport_error&&!missing.request_attempted&&missing.detail.find("публичный IP")!=std::string::npos,"Strict custom DoT missing pin must not launch/query");
        strict.pinned_peer="127.0.0.1";auto actual=probe_custom_dns_fixture(strict,"contour-owned-dns.test",1);if(expect=="custom-strict")need(actual.state==DnsHealthState::answered&&actual.valid_resolver_reply&&actual.values==std::vector<std::string>{"203.0.113.9"},"Owned strict custom DoT response");else need(!actual.valid_resolver_reply&&actual.state!=DnsHealthState::answered,"Untrusted strict custom DoT accepted");
        std::cout<<"PASS actual strict custom DoT owned fixture and production missing-pin guard "<<expect<<"\n";return 0;
    }
    if(argc==5&&expect=="custom-gateway"){auto strict=parse_custom_dns_endpoint(argv[2],"dot",false);gateway_test(strict,static_cast<unsigned short>(std::stoi(argv[4])),true);std::cout<<"PASS actual strict custom DoT owned local gateway\n";return 0;}
    if(argc==5&&(expect=="availability"||expect=="availability_reject")){
        DnsAvailabilityProvider provider{"owned",{{transport,argv[2],{}}}};need(observe_dns_availability(provider,[&](const auto&,const std::string& domain){return probe_secure_dns(endpoint,domain,1);},[]{return true;},{"contour-owned-dns.test","contour-ci.example.com"}),"Actual owned availability dispatch");
        const auto& sample=provider.transports.front();if(expect=="availability")need(sample.attempts.size()==1&&dns_health_evidence(sample)==DnsAvailabilityEvidence::usable,"Actual owned healthy transport rating");else need(sample.attempts.size()==2&&std::none_of(sample.attempts.begin(),sample.attempts.end(),[](const auto& r){return r.valid_resolver_reply;}),"Actual invalid TLS did not receive a DNS reply");
        std::cout<<"PASS actual owned availability "<<transport<<" "<<expect<<"\n";return 0;
    }
    if(argc==5&&expect=="scope"){bridge_scope_test(endpoint);std::cout<<"PASS native bridge scope "<<transport<<"\n";return 0;}
    if(argc==5){gateway_test(endpoint,static_cast<unsigned short>(std::stoi(argv[4])),expect=="gateway"||expect=="gateway6");std::cout<<"PASS native secure gateway "<<transport<<" "<<expect<<"\n";return 0;}
    for(auto type:{1,28}){
        auto r=probe_secure_dns(endpoint,"contour-owned-dns.test",static_cast<std::uint16_t>(type));
        if(expect=="answered"){
            const auto wanted=type==1?"203.0.113.9":Subnet6::text(Subnet6::parse("2001:db8::42").address);
            if(!r.request_attempted||!r.valid_resolver_reply||r.state!=DnsHealthState::answered||r.addresses!=1||r.values!=std::vector<std::string>{wanted}||r.http_protocol!=(transport=="dot"?"TLS/TCP":"QUIC/TLS"))throw std::runtime_error("Fixture response mismatch: "+r.detail);
        }
        else if(expect=="dns_error"){if(!r.request_attempted||!r.valid_resolver_reply||r.state!=DnsHealthState::dns_error||r.rcode!=3)throw std::runtime_error("NXDOMAIN not preserved: "+r.detail);}
        else if(expect=="reject"){if(r.valid_resolver_reply||r.state==DnsHealthState::answered||r.state==DnsHealthState::no_address)throw std::runtime_error("Untrusted transport returned valid data: "+r.detail);}
        else throw std::runtime_error("Unknown expectation");
    }
    std::stop_source stop;stop.request_stop();if(probe_secure_dns(endpoint,"contour-owned-dns.test",1,stop.get_token()).state!=DnsHealthState::cancelled)throw std::runtime_error("Cancellation failed");
    std::cout<<"PASS native "<<transport<<" "<<expect<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
