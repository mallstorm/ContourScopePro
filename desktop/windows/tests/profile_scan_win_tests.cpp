#include "loopback.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
using namespace contour;
void need(bool x,const char* error){if(!x)throw std::runtime_error(error);}
int wmain(int argc,wchar_t** argv){try{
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
        if(mode==L"reject"){need(good.first==0&&good.second==0,"Untrusted control accepted");return 0;}
        need(good.first==204&&good.second==204,"Trusted controls not observed");
        auto limited=probe_scan_controls_fixture(url("/control-204"),url("/control-429"));
        need(limited.first==204&&limited.second==429,"Control rate limit not observed");
        auto redirect=probe_scan_controls_fixture(url("/control-redirect"),url("/control-204"));
        need(redirect.first==302&&redirect.second==204,"Control redirect followed");
        std::stop_source cancelled;cancelled.request_stop();
        need(probe_scan_controls_fixture(url("/control-204"),url("/control-204"),cancelled.get_token()).cancelled,"Control cancellation not observed");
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
