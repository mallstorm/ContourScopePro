#include "loopback.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
using namespace contour;
void need(bool x,const char* error){if(!x)throw std::runtime_error(error);}
int wmain(int argc,wchar_t** argv){try{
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
