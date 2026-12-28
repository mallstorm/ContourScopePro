#include "loopback.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
using namespace contour;
void need(bool x,const char* error){if(!x)throw std::runtime_error(error);}
int wmain(int argc,wchar_t** argv){try{
    if(argc==5&&std::wstring(argv[1])==L"--native-local-socks"){
        NativeGateway gateway;auto profile=GatewayProfile::parse(utf8(argv[2]));
        auto target=Url::parse(utf8(argv[3]));bool good=std::wstring(argv[4])==L"success";
        gateway.start_native_socks(profile);
        for(int n=0;n<40&&gateway.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(50));
        need(gateway.poll()==GatewayPhase::listening&&gateway.native_socks_active(),"Native loopback listener absent");
        auto binding=gateway.probe_binding();need(binding&&binding->valid(),"Native listener binding absent");
        auto tcp_profile=GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(gateway.port()));
        auto tcp=source_tcp_preflight_fixture(tcp_profile);need(tcp.applicable&&tcp.connected&&tcp.ms>=0,"Owned TCP preflight did not measure listener");
        need(!source_tcp_preflight(tcp_profile).connected,"Production source TCP preflight accepted private loopback");
        // These protocols use UDP; their default metadata transport field must not cause a false TCP rejection.
        for(const std::string protocol:{"wireguard","hysteria2","tuic"}){auto udp=tcp_profile;udp.protocol=protocol;udp.transport="tcp";need(!source_tcp_preflight_fixture(udp).applicable,"UDP-only profile incorrectly subjected to TCP preflight");}

        std::stop_source halted;halted.request_stop();need(source_tcp_preflight_fixture(tcp_profile,halted.get_token()).cancelled,"Source TCP preflight cancellation not observed");
        // Reject unauthenticated and bad-password clients before any upstream connection.
        WSADATA data{};need(WSAStartup(MAKEWORD(2,2),&data)==0,"Winsock");
        struct Cleanup{~Cleanup(){WSACleanup();}} cleanup;
        struct Client{SOCKET s=INVALID_SOCKET;~Client(){if(s!=INVALID_SOCKET)closesocket(s);}};
        auto connect_client=[&](Client& c){c.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);need(c.s!=INVALID_SOCKET,"client socket");DWORD ms=3000;
            setsockopt(c.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));
            sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(gateway.port());
            need(connect(c.s,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"client connect");};
        auto exchange=[&](Client& c,const std::vector<unsigned char>& request,unsigned char a,unsigned char b){
            std::size_t offset=0;while(offset<request.size()){auto n=send(c.s,reinterpret_cast<const char*>(request.data()+offset),static_cast<int>(request.size()-offset),0);need(n>0,"client send");offset+=n;}
            unsigned char response[2]{};offset=0;while(offset<2){auto n=recv(c.s,reinterpret_cast<char*>(response+offset),static_cast<int>(2-offset),0);need(n>0,"client recv");offset+=n;}
            need(response[0]==a&&response[1]==b,"unexpected auth response");};
        {Client c;connect_client(c);exchange(c,{5,1,0},5,255);}
        {Client c;connect_client(c);exchange(c,{5,1,2},5,2);exchange(c,{1,1,'x',1,'x'},1,1);}
        const auto result=probe_gateway_binding(*binding,target,200,"owned native socks");
        if(good&&result.state!=ProfileHealthState::reachable)throw std::runtime_error("Native relay: "+result.detail);
        if(!good)need(result.state!=ProfileHealthState::reachable,"Native relay accepted failed upstream");
        gateway.stop();need(!binding->valid()&&gateway.poll()==GatewayPhase::off,"Native lease did not stop");need(!source_tcp_preflight_fixture(tcp_profile).connected,"Closed listener passed TCP preflight");
        need(probe_gateway_binding(*binding,target,200).state!=ProfileHealthState::reachable,"Stale local listener usable");
        std::cout<<"PASS native classic TCP relay, local auth, observed upstream, stop and stale binding refusal\n";return 0;
    }
    if(argc==6&&std::wstring(argv[1])==L"--source-https-pair"){
        auto exe=std::filesystem::absolute(argv[2]);auto profile=GatewayProfile::parse(utf8(argv[3]));auto base=utf8(argv[4]);auto mode=std::wstring(argv[5]);
        auto url=[&](const std::string& path){return Url::parse(base+path);};
        auto good=scan_source_profile_fixture(exe,profile,url("/pair-204"),url("/pair-503"));
        if(mode==L"reject"){need(good.state!=ProfileHealthState::reachable,"Untrusted source pair accepted");return 0;}
        need(good.state==ProfileHealthState::reachable&&good.http_code==204,"First source target not confirmed");
        auto fallback=scan_source_profile_fixture(exe,profile,url("/pair-503"),url("/pair-204"));
        need(fallback.state==ProfileHealthState::reachable&&fallback.http_code==204,"Second source target not confirmed");
        auto failed=scan_source_profile_fixture(exe,profile,url("/pair-429"),url("/pair-503"));
        need(failed.state!=ProfileHealthState::reachable&&failed.http_code==429,"Both failed or rate limit lost");
        std::stop_source cancelled;cancelled.request_stop();
        need(scan_source_profile_fixture(exe,profile,url("/pair-204"),url("/pair-204"),cancelled.get_token()).state==ProfileHealthState::cancelled,"Pair cancellation not observed");
        std::cout<<"PASS real ordered HTTPS source pair with first-success short circuit and verified fallback\n";return 0;
    }
    if(argc==4&&std::wstring(argv[1])==L"--scan-controls"){
        auto base=std::string(utf8(argv[2]));auto mode=std::wstring(argv[3]);
        auto url=[&](const std::string& path){return Url::parse(base+path);};
        auto good=probe_scan_controls_fixture(url("/control-204"),url("/control-204"));
        if(mode==L"reject"){need(good.first==0&&good.second==0,"Untrusted control accepted");need(!route_connectivity_healthy(probe_route_connectivity_fixture({url("/control-204"),url("/control-204"),url("/control-204")},7)),"Untrusted route connectivity accepted");return 0;}
        need(good.first==204&&good.second==204,"Trusted controls not observed");
        auto limited=probe_scan_controls_fixture(url("/control-204"),url("/control-429"));
        need(limited.first==204&&limited.second==429,"Control rate limit not observed");
        auto redirect=probe_scan_controls_fixture(url("/control-redirect"),url("/control-204"));
        need(redirect.first==302&&redirect.second==204,"Control redirect followed");
        std::stop_source cancelled;cancelled.request_stop();
        need(probe_scan_controls_fixture(url("/control-204"),url("/control-204"),cancelled.get_token()).cancelled,"Control cancellation not observed");
        auto before=probe_route_connectivity_fixture({url("/control-204"),url("/control-429"),url("/control-redirect")},3);
        need(before.code==std::array<int,3>{204,429,0}&&route_connectivity_healthy(before),"Baseline masked control");
        auto after_loss=probe_route_connectivity_fixture({url("/control-429"),url("/control-204"),url("/control-redirect")},7);
        need(after_loss.code==std::array<int,3>{429,204,302}&&!route_connectivity_retained(before,after_loss),"Changed control cannot hide loss of previously working site");
        auto after_good=probe_route_connectivity_fixture({url("/control-204"),url("/control-429"),url("/control-redirect")},1);
        need(route_connectivity_retained(before,after_good),"Retained ordinary connection not observed");
        need(!route_connectivity_healthy(probe_route_connectivity_fixture({url("/control-204"),url("/control-204"),url("/control-204")},7,cancelled.get_token())),"Cancelled route controls marked healthy");
        int calls=0;ScanFailureGuard guard([&]{++calls;return calls==1?good:limited;},2);guard.prepare();
        ProfileHealth failed;failed.state=ProfileHealthState::unavailable;failed.detail="Owned failure";
        need(guard.filter(failed).state==ProfileHealthState::unavailable,"Confirmed control incorrectly withheld first result");
        need(guard.filter(failed).state==ProfileHealthState::inconclusive&&calls==2,"Mass failure not withheld after refresh");
        need(guard.filter(failed).state==ProfileHealthState::inconclusive&&calls==2,"Unbounded repeat control");
        ProfileHealth success;success.state=ProfileHealthState::reachable;
        need(guard.filter(success).state==ProfileHealthState::reachable,"Real successful proxy suppressed");
        ScanFailureGuard rate([&]{return good;});rate.prepare();failed.http_code=429;
        need(rate.filter(failed).state==ProfileHealthState::inconclusive,"Target rate limit counted as proxy failure");
        std::cout<<"PASS real controls, rate limit, strict TLS, no redirect, guarded mass failures\n";return 0;
    }
    if(argc==7&&std::wstring(argv[1])==L"--classic-identity"){
        auto profile=GatewayProfile::parse(utf8(argv[2]));
        auto reference=observe_reference_ip_fixture(Url::parse(utf8(argv[5])));
        need(!reference.empty(),"owned reference IP not confirmed");
        auto result=observe_classic_identity_fixture(profile,Url::parse(utf8(argv[3])),Url::parse(utf8(argv[4])),reference);
        std::string expected=utf8(argv[6]);need(!result.ip.empty(),"owned exit IP absent");
        ProxyAnonymity category=ProxyAnonymity::unknown;
        if(expected=="elite")category=ProxyAnonymity::elite;
        else if(expected=="anonymous")category=ProxyAnonymity::anonymous;
        else if(expected=="transparent")category=ProxyAnonymity::transparent;
        if(result.anonymity!=category)throw std::runtime_error("Identity category mismatch: "+result.detail);
        std::cout<<"PASS native owned proxy reference/header observation "<<expected<<"\n";return 0;
    }
    if(argc==4&&std::wstring(argv[1]).starts_with(L"--classic-exit")){
        auto kind=std::wstring(argv[1]);auto result=observe_classic_exit_fixture(GatewayProfile::parse(utf8(argv[2])),Url::parse(utf8(argv[3])));
        if(kind==L"--classic-exit"){need(result.ip=="8.8.4.4"&&result.country=="US","observed IP/country mismatch");}
        else if(kind==L"--classic-exit-unknown"){need(result.ip=="8.8.4.4"&&result.country.empty(),"unknown country invented");}
        else need(result.ip.empty()&&result.country.empty(),"invalid or untrusted exit accepted");
        std::cout<<"PASS native classic exit observation\n";return 0;
    }
    if(argc==4&&(std::wstring(argv[1])==L"--classic"||std::wstring(argv[1])==L"--classic-reject")){
        const auto proxy=GatewayProfile::parse(utf8(argv[2]));const auto endpoint=Url::parse(utf8(argv[3]));
        need(classic_proxy_protocol(proxy),"classic protocol recognizer");
        const bool good=std::wstring(argv[1])==L"--classic";
        // Deliberately nonexistent executable: native classic scan must not launch any Go core.
        auto measured=scan_profile(std::filesystem::absolute(L"must-not-start-xray.exe"),proxy,endpoint,200,"owned classic proxy");
        if(good){if(measured.state!=ProfileHealthState::reachable)throw std::runtime_error(proxy.protocol+" native classic probe: "+measured.detail);}
        else need(measured.state!=ProfileHealthState::reachable,"native classic negative accepted");
        std::stop_source stop;stop.request_stop();need(scan_profile({},proxy,endpoint,200,{},stop.get_token()).state==ProfileHealthState::cancelled,"classic cancellation");
        std::cout<<"PASS native classic "<<proxy.protocol<<(good?" success":" refusal")<<"\n";return 0;
    }
    need(argc==2||argc==4,"Xray path");auto exe=std::filesystem::absolute(argv[1]);
    if(argc==4){need(std::wstring(argv[2])==L"--https","HTTPS argument");auto endpoint=Url::parse(utf8(argv[3]));need(endpoint.secure(),"HTTPS target required");auto result=probe_profile(exe,GatewayProfile::parse("direct"),endpoint,200);
        if(result.state!=ProfileHealthState::reachable)throw std::runtime_error("HTTPS via verified peer failed: "+result.detail);std::cout<<"PASS trusted HTTPS via actual owned proxy TCP peer\n";return 0;}
    LoopbackFixture target;
    auto direct=GatewayProfile::parse("direct");auto url=Url::parse(target.url("/200"));
    auto first=probe_profile(exe,direct,url,200,"status: ready.*");
    if(first.state!=ProfileHealthState::reachable)throw std::runtime_error("Direct fixture failed: "+first.detail);
    auto bad_status=probe_profile(exe,direct,Url::parse(target.url("/403")),200);
    need(bad_status.state==ProfileHealthState::unexpected_http&&bad_status.http_code==403,"HTTP 403 accepted as reachable");
    NativeGateway upstream;upstream.start(exe,direct);
    for(int n=0;n<100&&upstream.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
    need(upstream.poll()==GatewayPhase::listening,"Owned upstream not running");
    auto bound=upstream.probe_binding();need(bound&&bound->valid(),"Existing listener binding unavailable");auto before_bound=target.requests.load();
    auto active=probe_gateway_binding(*bound,url,200,"status: ready.*");need(active.state==ProfileHealthState::reachable&&target.requests.load()==before_bound+1&&bound->port()==upstream.port(),"Actual existing gateway probe failed");
    auto profile=GatewayProfile::parse("socks5://"+upstream.user()+":"+upstream.password()+"@127.0.0.1:"+std::to_string(upstream.port()));
    auto proxied=probe_profile(exe,profile,url,200,"status: ready.*");
    if(proxied.state!=ProfileHealthState::reachable)throw std::runtime_error("Two-hop fixture failed: "+proxied.detail);
    upstream.stop();auto before=target.requests.load();need(!bound->valid(),"Stopped owner still accepted");need(probe_gateway_binding(*bound,url,200).state!=ProfileHealthState::reachable&&target.requests.load()==before,"Stale binding bypassed stopped proxy");auto down=probe_profile(exe,profile,url,200,"status: ready.*");
    need(down.state!=ProfileHealthState::reachable,"Offline upstream bypassed");
    need(target.requests.load()==before,"HTTP request reached fixture without the selected upstream");
    std::stop_source cancelled;cancelled.request_stop();need(probe_profile(exe,direct,url,200,{},cancelled.get_token()).state==ProfileHealthState::cancelled,"Cancel failed");
    std::cout<<"PASS native profile health check, exact HTTP status, owned upstream and no direct fallback, cancellation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
