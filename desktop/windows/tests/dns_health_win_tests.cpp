#include <winsock2.h>
#include <ws2tcpip.h>
#include "contour/dns_health.hpp"
#include "contour/route_check_scope.hpp"
#include "contour/dns_availability.hpp"
#include "contour/profile_scan_win.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <vector>
#include <array>
using namespace contour;

namespace{
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock init");}~Wsa(){WSACleanup();}};
struct TestSocket{SOCKET s=INVALID_SOCKET;~TestSocket(){if(s!=INVALID_SOCKET)closesocket(s);}};
bool connect_local(TestSocket& sock,unsigned short port){
    sock.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(sock.s==INVALID_SOCKET)throw std::runtime_error("fixture socket");
    DWORD timeout=2000;setsockopt(sock.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));setsockopt(sock.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
    return connect(sock.s,reinterpret_cast<const sockaddr*>(&a),sizeof(a))==0;
}
void bytes(TestSocket& sock,const std::vector<unsigned char>& data){
    std::size_t pos=0;while(pos<data.size()){auto n=send(sock.s,reinterpret_cast<const char*>(data.data()+pos),static_cast<int>(data.size()-pos),0);if(n<=0)throw std::runtime_error("fixture send");pos+=static_cast<std::size_t>(n);}
}
std::vector<unsigned char> response(TestSocket& sock,std::size_t size){
    std::vector<unsigned char> data(size);std::size_t pos=0;while(pos<size){auto n=recv(sock.s,reinterpret_cast<char*>(data.data()+pos),static_cast<int>(size-pos),0);if(n<=0)throw std::runtime_error("fixture receive");pos+=static_cast<std::size_t>(n);}return data;
}
void auth_policy(NativeSmartDnsGateway& gateway){
    Wsa wsa;
    {TestSocket sock;if(!connect_local(sock,gateway.port()))throw std::runtime_error("noauth connection");bytes(sock,{5,1,0});if(response(sock,2)!=std::vector<unsigned char>{5,255})throw std::runtime_error("unauthenticated SOCKS accepted");}
    {TestSocket sock;if(!connect_local(sock,gateway.port()))throw std::runtime_error("wrong auth connection");bytes(sock,{5,1,2});if(response(sock,2)!=std::vector<unsigned char>{5,2})throw std::runtime_error("SOCKS auth unavailable");bytes(sock,{1,1,'x',1,'y'});if(response(sock,2)!=std::vector<unsigned char>{1,1})throw std::runtime_error("wrong credentials accepted");}
    {TestSocket sock;if(!connect_local(sock,gateway.port()))throw std::runtime_error("literal connection");bytes(sock,{5,1,2});if(response(sock,2)!=std::vector<unsigned char>{5,2})throw std::runtime_error("SOCKS auth unavailable");
        auto user=gateway.user(),pass=gateway.password();std::vector<unsigned char> auth{1,static_cast<unsigned char>(user.size())};
        auth.insert(auth.end(),user.begin(),user.end());auth.push_back(static_cast<unsigned char>(pass.size()));auth.insert(auth.end(),pass.begin(),pass.end());
        bytes(sock,auth);if(response(sock,2)!=std::vector<unsigned char>{1,0})throw std::runtime_error("valid credentials rejected");
        bytes(sock,{5,1,0,1,127,0,0,1,0,80});auto reply=response(sock,10);if(reply[0]!=5||reply[1]!=8)throw std::runtime_error("literal IP accepted");
    }
}
void test_gateway(const Url& endpoint,bool trusted){
    NativeSmartDnsGateway gateway;
    gateway.start(endpoint);if(gateway.poll()!=SmartDnsGatewayPhase::error)throw std::runtime_error("production accepted private DoH");
    gateway.start_fixture(endpoint);
    for(int i=0;i<50&&gateway.poll()==SmartDnsGatewayPhase::starting;++i)std::this_thread::sleep_for(std::chrono::milliseconds(40));
    if(gateway.poll()!=SmartDnsGatewayPhase::listening||!gateway.port())throw std::runtime_error("Smart DNS listener not confirmed: "+gateway.error());
    const auto port=gateway.port();auth_policy(gateway);
    auto binding=gateway.probe_binding();if(!binding||!binding->valid())throw std::runtime_error("Smart DNS binding invalid");
    auto target=Url::parse("https://contour-ci.example.com:"+std::to_string(endpoint.port)+"/dns-service-get");
    auto get=probe_gateway_binding(*binding,target,200,"owned smart DNS");
    if(trusted){
        if(get.state!=ProfileHealthState::reachable)throw std::runtime_error("real SOCKS DNS GET failed: "+get.detail);
        auto head=probe_gateway_https_head(*binding,Url::parse("https://contour-ci.example.com:"+std::to_string(endpoint.port)+"/dns-service"));
        if(head.state!=ProfileHealthState::reachable||head.http_code!=403)throw std::runtime_error("SOCKS HEAD did not distinguish response: "+head.detail);
    }else if(get.state!=ProfileHealthState::unavailable)throw std::runtime_error("untrusted resolver passed");
    gateway.request_stop();if(binding->valid())throw std::runtime_error("stale binding remained valid after stop");
    if(probe_gateway_binding(*binding,target,200).state!=ProfileHealthState::unavailable)throw std::runtime_error("stale binding connected");
    for(int n=0;n<100&&gateway.poll()==SmartDnsGatewayPhase::stopping;++n)std::this_thread::sleep_for(std::chrono::milliseconds(30));
    if(gateway.poll()!=SmartDnsGatewayPhase::off)throw std::runtime_error("Smart DNS stop not confirmed");
    Wsa wsa;TestSocket closed;if(connect_local(closed,port))throw std::runtime_error("Smart DNS port still listening");
    std::cout<<"PASS owned native Smart DNS SOCKS gateway "<<(trusted?"trusted":"untrusted")<<"\n";
}
}

int main(int argc,char** argv){try{
    if(argc!=3&&argc!=4)throw std::runtime_error("endpoint and expectation required");
    auto url=Url::parse(argv[1]);std::string expected=argv[2];
    if(expected=="custom-doh"||expected=="custom-doh-reject"){
        if(url.host!="127.0.0.1"||!url.secure()||url.path!="/dns-custom")throw std::runtime_error("Owned custom DoH fixture input");
        SecureDnsEndpoint endpoint{SecureDnsTransport::doh,"contour-ci.example.com",url.port,"127.0.0.1",url.path,true};auto missing=endpoint;missing.pinned_peer.clear();auto rejected=probe_secure_dns(missing,"contour-ci.example.com",1);if(rejected.state!=DnsHealthState::transport_error||rejected.request_attempted||rejected.detail.find("публичный IP")==std::string::npos)throw std::runtime_error("Strict custom DoH missing pin reached production probe");
        auto a=probe_custom_dns_fixture(endpoint,"contour-ci.example.com",1);
        if(expected=="custom-doh-reject"){if(a.state==DnsHealthState::answered||a.valid_resolver_reply)throw std::runtime_error("Untrusted custom DoH accepted");}
        else {
            auto aaaa=probe_custom_dns_fixture(endpoint,"contour-ci.example.com",28);
            if(a.state!=DnsHealthState::answered||aaaa.state!=DnsHealthState::answered||a.values!=std::vector<std::string>{"127.0.0.1"}||aaaa.values!=std::vector<std::string>{"::1"}||a.http_protocol!="HTTPS/TLS")throw std::runtime_error("Actual pinned custom DoH DNS A/AAAA failed: "+a.detail+" / "+aaaa.detail);
            auto wrong=endpoint;wrong.host="wrong.contour-ci.example.com";auto bad=probe_custom_dns_fixture(wrong,"contour-ci.example.com",1);if(bad.state==DnsHealthState::answered||bad.valid_resolver_reply)throw std::runtime_error("Wrong TLS hostname accepted");
            auto redirect=endpoint;redirect.https_path="/dns-custom-redirect";bad=probe_custom_dns_fixture(redirect,"contour-ci.example.com",1);if(bad.state==DnsHealthState::answered||bad.valid_resolver_reply)throw std::runtime_error("Redirect accepted in pinned custom DoH");
        }
        auto local_endpoint=parse_custom_dns_endpoint("https://127.0.0.1:"+std::to_string(url.port)+"/dns-custom-gateway","doh",false);NativeSmartDnsGateway gateway;gateway.start(local_endpoint);if(gateway.poll()!=SmartDnsGatewayPhase::error)throw std::runtime_error("Production custom gateway accepted private resolver");
        gateway.start_secure_fixture(local_endpoint,url.port);for(unsigned i=0;i<50&&gateway.poll()==SmartDnsGatewayPhase::starting;++i)std::this_thread::sleep_for(std::chrono::milliseconds(40));
        if(gateway.poll()!=SmartDnsGatewayPhase::listening)throw std::runtime_error("Owned custom gateway not listening");auth_policy(gateway);auto binding=gateway.probe_binding();if(!binding||!binding->valid())throw std::runtime_error("Owned custom gateway binding missing");
        auto fetched=probe_gateway_binding(*binding,Url::parse("https://contour-ci.example.com:"+std::to_string(url.port)+"/dns-custom-target"),200,"owned custom DNS");
        if((expected=="custom-doh"&&fetched.state!=ProfileHealthState::reachable)||(expected=="custom-doh-reject"&&fetched.state!=ProfileHealthState::unavailable))throw std::runtime_error("Owned custom gateway target result: "+fetched.detail);
        gateway.request_stop();if(binding->valid())throw std::runtime_error("Custom gateway binding survived stop");for(unsigned i=0;i<100&&gateway.poll()==SmartDnsGatewayPhase::stopping;++i)std::this_thread::sleep_for(std::chrono::milliseconds(30));if(gateway.poll()!=SmartDnsGatewayPhase::off)throw std::runtime_error("Owned custom gateway stop failed");
        std::cout<<"PASS owned custom DoH pinned peer, exact TLS hostname and HTTPS path, trust/redirect refusal, actual authenticated SOCKS gateway\n";return 0;
    }
    if(expected=="availability-control"){
        if(argc!=4||url.host!="127.0.0.1")throw std::runtime_error("Owned control and unreachable loopback endpoint required");
        auto down=Url::parse(argv[3]);if(!down.secure()||down.host!="127.0.0.1"||down.port==url.port)throw std::runtime_error("Wrong owned failure endpoint");
        auto base="https://127.0.0.1:"+std::to_string(url.port);
        auto controls=std::array<Url,3>{Url::parse(base+"/control-204"),Url::parse(base+"/control-204"),Url::parse(base+"/control-204")};
        auto before=probe_route_connectivity_fixture(controls,7);if(!route_connectivity_healthy(before))throw std::runtime_error("Independent owned HTTPS control failed");
        std::vector<DnsAvailabilityProvider> rows={{"good",{{"doh",base+"/dns",{}}}},{"down",{{"doh",down.string(),{}}}},{"forbidden",{{"doh",base+"/dns-http-403",{}}}},{"rate",{{"doh",base+"/dns-http-429",{}}}},{"unavailable-http",{{"doh",base+"/dns-http-error",{}}}},{"invalid-mime",{{"doh",base+"/dns-html",{}}}}};
        for(auto& row:rows)if(!observe_dns_availability(row,[](const auto& t,const std::string& name){return probe_doh(Url::parse(t.endpoint),name,1);},[]{return true;},{"contour-ci.example.com","other.example.com"}))throw std::runtime_error("Owned control dispatcher failed");
        auto after=probe_route_connectivity_fixture(controls,7);if(!route_connectivity_retained(before,after))throw std::runtime_error("Owned HTTPS control not retained");
        auto ledger=fresh_dns_ledger();const std::string network(64,'a');record_dns_availability(ledger,network,rows,true,"2026-12-29");
        for(const auto& row:rows){
            bool quarantined=dns_quarantined(ledger,network,row.id,dns_endpoint_signature(row));if(quarantined!=(row.id=="down"))throw std::runtime_error("Unexpected owned quarantine "+row.id);
            auto rating=dns_measured_rating(ledger,network,row.id,"doh",row.transports[0].endpoint);
            if(row.id=="good"?rating.total!=1||rating.usable!=1:row.id=="down"?rating.total!=2||rating.usable!=0:rating.total!=0)throw std::runtime_error("Incorrect owned rating denominator "+row.id);
            if(row.id=="forbidden"||row.id=="rate"||row.id=="unavailable-http")for(const auto& h:row.transports[0].attempts)if(h.upstream_nonresponse||h.http_code==0)throw std::runtime_error("HTTP reply mislabeled as upstream failure");
        }
        std::cout<<"PASS independent owned HTTPS controls, real refused transport, HTTP 403/429/503 and malformed MIME unknown, valid DNS rating"<<std::endl;return 0;
    }
    if(expected=="matrix"||expected=="matrix-reject"){
        auto target=[&](const char* path){return Url::parse("https://contour-ci.example.com:"+std::to_string(url.port)+path);};
        std::vector<DnsMatrixTarget> targets{{"First",target("/matrix-200")},{"Second",target("/matrix-403")}};
        // Strict per-control retention: a different newly responding host cannot
        // hide loss of all previously successful controls, and HTTP 403 is not success.
        if(!route_connectivity_healthy(RouteConnectivity{{200,0,403}})||route_connectivity_healthy(RouteConnectivity{{0,403,0}})||!route_connectivity_retained(RouteConnectivity{{200,0,403}},RouteConnectivity{{204,0,0}})||route_connectivity_retained(RouteConnectivity{{200,0,0}},RouteConnectivity{{0,204,403}}))throw std::runtime_error("Route connectivity retention classification");
        auto row=probe_dns_matrix_fixture(url,targets);
        if(expected=="matrix-reject"){
            if(!row.complete||row.https_ok||row.http_response||row.dns_answered)throw std::runtime_error("Untrusted matrix reported success");
        }else{
            if(!row.complete||row.hosts.size()!=2||row.https_ok!=1||row.http_response!=2||row.dns_answered!=2||!row.hosts[0].ipv4||!row.hosts[1].ipv4||row.hosts[0].ipv4->http_code!=200||row.hosts[1].ipv4->http_code!=403)throw std::runtime_error("Measured matrix lost distinct HTTP outcomes");
            DnsObservationClock clock;const auto network_a=clock.observe("owned-A",7);
            const auto required=dns_target_signature(targets);
            if(!dns_matrix_current(row,url.string(),required,network_a,clock.stamp,true))throw std::runtime_error("Fresh owned matrix rejected");
            if(dns_matrix_current(row,url.string()+"/different",required,network_a,clock.stamp,true)||dns_matrix_current(row,url.string(),dns_target_signature({targets.front()}),network_a,clock.stamp,true)||dns_matrix_current(row,url.string(),required,network_a,clock.stamp,false))throw std::runtime_error("Mismatched endpoint/target/cancel accepted");
            const std::vector<DnsMatrixTarget> same_targets{{"Same",target("/matrix-switch")}};
            const auto same_required=dns_target_signature(same_targets);
            auto pass_a=probe_dns_matrix_fixture(url,same_targets);
            if(!dns_matrix_current(pass_a,url.string(),same_required,network_a,clock.stamp,true)||pass_a.https_ok!=1)throw std::runtime_error("Current A switch fixture did not pass");
            const auto network_b=clock.observe("owned-B",7);
            if(dns_matrix_current(row,url.string(),required,network_a,network_b,true)||dns_matrix_current(pass_a,url.string(),same_required,network_a,network_b,true))throw std::runtime_error("Old network A matrix visible on B");
            auto fail_b=probe_dns_matrix_fixture(url,same_targets);
            if(!dns_matrix_current(fail_b,url.string(),same_required,network_b,clock.stamp,true)||fail_b.https_ok||!fail_b.hosts.front().ipv4||fail_b.hosts.front().ipv4->http_code!=403||pass_a.id!=fail_b.id||pass_a.transport!=fail_b.transport||pass_a.endpoint!=fail_b.endpoint)throw std::runtime_error("Current B failure on same endpoint and target set not distinguished");
            const auto again_a=clock.observe("owned-A",7);
            if(dns_matrix_current(row,url.string(),required,network_a,again_a,true))throw std::runtime_error("A/B/A revived previous result");
            unsigned calls=0;auto interrupted=probe_dns_matrix_fixture(url,targets,{},[&]{if(++calls==2){clock.observe("owned-B",7);clock.observe("owned-A",7);}return dns_observation_current(again_a,clock.stamp,true);});
            if(interrupted.complete||dns_matrix_current(interrupted,url.string(),required,again_a,clock.stamp,true))throw std::runtime_error("Observed transition during real query accepted");
            clock.observe("owned-A",8);if(dns_matrix_current(row,url.string(),required,network_a,clock.stamp,true))throw std::runtime_error("Route epoch change accepted");
            std::cout<<"PASS owned DNS evidence endpoint and complete target scope, A/B/A, cancelled and mid-run invalidation\n";
            auto other=probe_dns_matrix_fixture(url,{{"First",target("/matrix-403")},{"Second",target("/matrix-403")}});
            if(!other.complete||other.https_ok||other.http_response!=2||!dns_matrix_precedes(row,other)||dns_matrix_precedes(other,row))throw std::runtime_error("Matrix ranking did not prefer observed successful HTTP");
            std::stop_source cancelled;cancelled.request_stop();if(probe_dns_matrix_fixture(url,targets,cancelled.get_token()).complete)throw std::runtime_error("Cancelled matrix marked complete");
            if(probe_dns_matrix("public","public","doh",url.string(),targets).complete)throw std::runtime_error("Production accepted private resolver");
        }
        std::cout<<"PASS owned real matrix distinct status, count and ranking\n";return 0;
    }
    if(expected=="gateway"||expected=="gateway-reject"){test_gateway(url,expected=="gateway");return 0;}
    if(expected=="access"||expected=="access-reject"){
        auto target=Url::parse("https://contour-ci.example.com:"+std::to_string(url.port)+"/dns-service");
        auto a=probe_doh(url,target.host,1);
        if(expected=="access-reject"){
            if(a.state!=DnsHealthState::transport_error)throw std::runtime_error("untrusted resolver accepted");
            auto denied=probe_dns_address_https_fixture(target,"127.0.0.1");if(denied.state!=ProfileHealthState::unavailable||route_check_http(denied.state==ProfileHealthState::reachable,denied.http_code).response)throw std::runtime_error("untrusted target accepted");
        }else{
            if(a.state!=DnsHealthState::answered||a.values.size()!=1||a.values[0]!="127.0.0.1")throw std::runtime_error("fixture DNS address not received: "+a.detail);
            auto result=probe_dns_address_https_fixture(target,a.values[0]);
            if(result.state!=ProfileHealthState::reachable||result.http_code!=403)throw std::runtime_error("exact DNS HTTPS HEAD not confirmed: "+result.detail);const auto observed=route_check_http(result.state==ProfileHealthState::reachable,result.http_code);if(!observed.response||observed.successful)throw std::runtime_error("Routing check policy confused actual strict DNS403 with access");std::cout<<"PASS actual owned strict DNS403 is a response, not service success\n";
            if(probe_dns_address_https(target,a.values[0]).state!=ProfileHealthState::unavailable)throw std::runtime_error("production accepted private address");
            std::stop_source stop;stop.request_stop();
            if(probe_dns_address_https_fixture(target,a.values[0],stop.get_token()).state!=ProfileHealthState::cancelled)throw std::runtime_error("cancel ignored");
            if(probe_dns_address_https_fixture(target,"127.0.0.2").state!=ProfileHealthState::unavailable)throw std::runtime_error("unexpected fixture address accepted");
        }
        std::cout<<"PASS DNS HTTPS exact address "<<expected<<"\n";return 0;
    }
    auto a=probe_doh(url,"chatgpt.com",1),aaaa=probe_doh(url,"chatgpt.com",28);
    if(expected=="answered"||expected=="answered_h2"){if(a.state!=DnsHealthState::answered||aaaa.state!=DnsHealthState::answered||a.addresses!=1||aaaa.addresses!=1)throw std::runtime_error(a.detail+" / "+aaaa.detail);if(url.host=="127.0.0.1"&&(a.endpoint_peer!="127.0.0.1"||aaaa.endpoint_peer!="127.0.0.1"))throw std::runtime_error("Actual authenticated DoH peer not captured: "+a.endpoint_peer+" / "+aaaa.endpoint_peer);if(expected=="answered_h2"&&(a.http_protocol!="HTTP/2"||aaaa.http_protocol!="HTTP/2"))throw std::runtime_error("HTTP/2 ALPN not negotiated: "+a.http_protocol+" / "+aaaa.http_protocol);}
    else if(expected=="no_address"){if(a.state!=DnsHealthState::no_address||aaaa.state!=DnsHealthState::no_address)throw std::runtime_error("unrelated answer passed");}
    else if(expected=="dns_error"){if(a.state!=DnsHealthState::dns_error||a.rcode!=3||aaaa.state!=DnsHealthState::dns_error)throw std::runtime_error("NXDOMAIN not distinguished");}
    else if(expected=="reject"){if(a.upstream_nonresponse||aaaa.upstream_nonresponse||a.state!=DnsHealthState::transport_error||aaaa.state!=DnsHealthState::transport_error)throw std::runtime_error("invalid DoH accepted");}
    else throw std::runtime_error("unknown expected state");
    std::stop_source stop;stop.request_stop();
    if(probe_doh(url,"chatgpt.com",1,stop.get_token()).state!=DnsHealthState::cancelled)throw std::runtime_error("cancellation failed");
    std::cout<<"PASS native DoH test "<<expected<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
