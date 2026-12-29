#include "loopback.hpp"
#include "contour/platform.hpp"
#include "contour/lan_win.hpp"
#include "contour/batch.hpp"
#include <iostream>
#include <algorithm>
#include <stdexcept>
using namespace contour;
int main() {
 try {
    LoopbackFixture fixture;int checks=0;
    auto require=[&](bool ok,const std::string& label){++checks;if(!ok)throw std::runtime_error(label);};
    for(auto [path,result]:std::vector<std::pair<std::string,std::string>>{{"/200","success"},{"/403","access_denied"},{"/451","access_denied"},{"/404","not_found"},{"/429","rate_limited"},{"/503","server_error"},{"/redirect","success"},{"/cross","redirect"},{"/loop","redirect"}}) {
        ProbeOptions options;options.target=Url::parse(fixture.url(path));
        auto report=diagnose(options);
        std::cout<<path<<" "<<task_state_name(report.state)<<" "<<report.result<<"\n";
        require(report.state==TaskState::completed&&report.result==result,"HTTP fixture "+path);
        require(!report.facts.empty(),"Measured facts");
    }
    ProbeOptions rule;rule.target=Url::parse(fixture.url());rule.rule=SiteRule::parse("200","missing");auto report=diagnose(rule);
    require(report.result=="marker_not_found","literal marker mismatch");
    rule.rule=SiteRule::parse("200","ready.*");report=diagnose(rule);require(report.result=="success","literal marker match");
    rule.target=Url::parse(fixture.url("/large"));rule.body_limit=32;report=diagnose(rule);require(report.result=="no_content","body budget not false marker failure");
    std::stop_source cancelled;cancelled.request_stop();report=diagnose(rule,cancelled.get_token());require(report.state==TaskState::cancelled,"cancel before first request");
    rule.target=Url::parse(fixture.url("/slow"));rule.timeout_ms=500;
    std::jthread run([&](std::stop_token stop){report=diagnose(rule,stop);});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));run.request_stop();run.join();require(report.state==TaskState::cancelled,"cancel during response wait");
    if(const char* tls=std::getenv("CONTOUR_TEST_TLS_URL")) {
        rule.target=Url::parse(tls);rule.timeout_ms=1000;report=diagnose(rule);
        require(report.state==TaskState::failed,"untrusted TLS must fail closed");
        bool secure_error=false;for(auto& f:report.facts)if(f.stage=="TLS/HTTP"&&f.state=="error")secure_error=true;
        require(secure_error,"TLS failure is a distinct observation");
    }

    ProbeOptions blocking;blocking.target=Url::parse(fixture.url("/451"));blocking.blocking=true;blocking.trace_network=true;blocking.route_context="owned fixture";blocking.total_timeout_ms=45000;
    auto denied=diagnose(blocking);require(denied.state==TaskState::completed&&denied.result=="access_denied"&&denied.route=="owned fixture","HTTP 451 separate from network failure");
    bool ping=false,trace=false,assessment=false;for(const auto& f:denied.facts){if(f.stage=="Ping"&&f.state=="ok")ping=true;if(f.stage=="Trace"&&f.state=="reached")trace=true;if(f.stage=="Assessment"&&f.detail.find("451")!=std::string::npos)assessment=true;}
    require(ping&&trace&&assessment,"Real Windows IPv4 ICMP ping+TTL trace and diagnosis");const auto denied_timing=diagnostic_timings(denied);require(denied_timing[0].samples==1&&denied_timing[1].samples==1&&denied_timing[2].samples==0&&denied_timing[3].samples==1,"Owned plain HTTP diagnostic stage timings are not actual");
    blocking.target=Url::parse(fixture.url("/200"));blocking.trace_network=false;const auto quick=diagnose(blocking);const auto quick_timing=diagnostic_timings(quick);require(quick.result=="success"&&quick_timing[0].samples==1&&quick_timing[1].samples==1&&quick_timing[3].samples==1&&std::none_of(quick.facts.begin(),quick.facts.end(),[](const auto& f){return f.stage=="Ping"||f.stage=="Trace";}),"Quick diagnostic unexpectedly measured ICMP or lost actual HTTP");
    auto six=trace_ip("::1",2);bool ping6=false,trace6=false;for(const auto& f:six){if(f.stage=="Ping"&&f.state=="ok")ping6=true;if(f.stage=="Trace"&&f.state=="reached")trace6=true;}
    require(ping6&&trace6,"Real Windows IPv6 ICMP ping and trace");
    require(trace_ip("127.0.0.1",2,cancelled.get_token()).empty(),"Trace pre-cancel");

    auto neighbors=diagnose_neighbors("owned CI runner");require(neighbors.state==TaskState::completed,"Native ARP/ND cache API");
    SOCKET reserved=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);require(reserved!=INVALID_SOCKET,"Closed owned socket fixture");
    struct CloseReserved{SOCKET s;~CloseReserved(){closesocket(s);}} reserved_owner{reserved};
    sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    require(bind(reserved,reinterpret_cast<sockaddr*>(&local),sizeof(local))==0,"Bind non-listening port");int local_size=sizeof(local);require(getsockname(reserved,reinterpret_cast<sockaddr*>(&local),&local_size)==0,"Non-listening port number");
    auto port_result=diagnose_ports("127.0.0.1",{fixture.port,ntohs(local.sin_port)},"owned loopback");
    bool open_port=false,closed_port=false;for(const auto& f:port_result.facts){std::cout<<"TCP fixture "<<f.stage<<" "<<f.state<<" "<<f.detail<<" ("<<f.elapsed_ms<<" ms)\n";if(f.stage=="Port"){if(f.state=="open"&&f.detail.starts_with("TCP "+std::to_string(fixture.port)+" "))open_port=true;if(f.state=="closed"&&f.detail.starts_with("TCP "+std::to_string(ntohs(local.sin_port))+" "))closed_port=true;}}
    require(port_result.state==TaskState::completed&&port_result.units_done==2&&open_port&&closed_port,"Actual owned TCP open/refused checks");
    auto no_public=diagnose_ports("8.8.8.8",{443},"fixture");require(no_public.state==TaskState::failed&&no_public.units_done==0,"Public range rejected before connect");
    auto stopped_ports=diagnose_ports("127.0.0.1",{fixture.port},"fixture",cancelled.get_token());require(stopped_ports.state==TaskState::cancelled&&stopped_ports.units_done==0,"Port pre-cancel");
    auto exposure=diagnose_exposure(parse_exposure_target("127.0.0.1"),{fixture.port,ntohs(local.sin_port)},"owned loopback");
    bool exposure_open=false,exposure_closed=false,unconfirmed=false;for(const auto& f:exposure.facts){if(f.stage=="Port"&&f.state=="open")exposure_open=true;if(f.stage=="Port"&&f.state=="closed")exposure_closed=true;if(f.stage=="Итог"&&f.detail.find("Доступ из интернета не подтверждён")!=std::string::npos)unconfirmed=true;}
    require(exposure.state==TaskState::completed&&exposure.units_done==2&&exposure_open&&exposure_closed&&unconfirmed,"Exposure local TCP evidence, no external proof");
    auto exposure_cancel=diagnose_exposure(parse_exposure_target("127.0.0.1"),{fixture.port},"fixture",cancelled.get_token());require(exposure_cancel.state==TaskState::cancelled&&exposure_cancel.units_done==0,"Exposure cancelled before sockets");
    auto plan=BatchPlan::parse_loopback(fixture.url("/200")+"\n"+fixture.url("/403")+"\n"+fixture.url("/429"));
    auto batch=run_batch(plan,[](const Url& target,const SiteRule& rule,std::stop_token stop,int remaining){ProbeOptions p;p.target=target;p.rule=rule;p.total_timeout_ms=std::min(remaining,20000);return diagnose(p,stop);});
    require(batch.children.size()==3&&batch.aggregate.result=="partial_failure","real WinHTTP loopback batch");
    std::cout<<"PASS "<<checks<<" Windows platform checks on loopback only\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
}
