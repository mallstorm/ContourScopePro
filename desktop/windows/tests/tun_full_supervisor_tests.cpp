#include <windows.h>
#include "contour/tunnel_run_win.hpp"
#include "contour/platform.hpp"
#include "contour/route_monitor_win.hpp"
#include <memory>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <thread>
using namespace contour;
int wmain(int argc,wchar_t** argv){try{
    wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true")throw std::runtime_error("Disposable CI full-tunnel fixture only");
    if(argc==2&&std::wstring(argv[1])==L"--assess-recovery"){std::string raw;if(!std::getline(std::cin,raw)||raw.size()>4096)throw std::runtime_error("Missing recovery proof");auto result=assess_route_recovery(Json::parse(raw),false);std::cout<<result.dump()<<std::endl;return result.value("confirmed",false)?0:1;}
    const bool system_loss=argc==14&&std::wstring(argv[9])==L"--system-dns-loss";const bool system_dns=(argc==14&&std::wstring(argv[9])==L"--system-dns")||system_loss;const bool combined=argc==15&&std::wstring(argv[9])==L"--combined";const bool secure_split=argc==14&&std::wstring(argv[9])==L"--secure-split";const bool custom_split=argc==13&&std::wstring(argv[9])==L"--custom-split";const bool traffic_fixture=argc==13&&std::wstring(argv[9])==L"--traffic";const bool split=(argc==12&&std::wstring(argv[9])==L"--split")||combined||secure_split||custom_split||traffic_fixture||system_dns;const bool alternate=argc==10&&std::wstring(argv[9])==L"--singbox";const bool private_fixture=argc==11&&std::wstring(argv[9])==L"--private";const bool rotation=argc==11&&std::wstring(argv[9])==L"--rotation";const bool score=argc==11&&std::wstring(argv[9])==L"--score";if(argc!=9&&!alternate&&!private_fixture&&!rotation&&!score&&!split)throw std::runtime_error("core, name, GUID, allowed client, denied client, local SOCKS port, local DoH URL");
    auto port=std::stoul(argv[6]);if(!port||port>65535)throw std::runtime_error("Invalid local SOCKS fixture port");
    TunnelOptions plan;plan.interface_name=utf8(argv[2]);plan.guid=utf8(argv[3]);
    if(!plan.interface_name.starts_with("ContourLabFull-"))throw std::runtime_error("Invalid full fixture name");
    // Explicit direct default preserves existing CI service connectivity. Test traffic is only owned loopback.
    plan.default_exit=GatewayProfile::parse("direct");plan.allow_direct_default=true;
    plan.dns_exit=GatewayProfile::parse("direct");plan.allow_direct_dns=true;plan.doh_url="https://1.1.1.1/dns-query";
    auto endpoint=Url::parse(utf8(argv[7]));if(!endpoint.secure()||endpoint.host!="127.0.0.1")throw std::runtime_error("DoH must be the owned TLS fixture");
    plan.smart_dns.push_back({"fixture",endpoint.string(),{"contour-full-fixture.test"}});
    auto allowed=normalize_process_route_path(utf8(argv[4])),denied=normalize_process_route_path(utf8(argv[5]));
    if(split){
        auto second=Url::parse(utf8(argv[10])),ordinary=Url::parse(utf8(argv[11]));
        if(!second.secure()||!ordinary.secure()||second.host!="127.0.0.1"||ordinary.host!="127.0.0.1"||second.string()==endpoint.string()||ordinary.string()==second.string()||ordinary.string()==endpoint.string())throw std::runtime_error("Split fixture requires three distinct owned TLS DNS endpoints");
        plan.doh_url=ordinary.string();plan.smart_dns={{"alpha",endpoint.string(),{"alpha.contour.test"}},{"beta",second.string(),{"beta.contour.test"}}};
        plan.cards={{allowed,GatewayProfile::parse("direct"),{"alpha.contour.test"}},{allowed,GatewayProfile::parse("direct"),{"beta.contour.test"}},
                    {allowed,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(port)),{"media.contour.test"},true},{denied,std::nullopt,{}}};
        if(system_dns){const auto ordinary_port=std::stoul(argv[12]);if(ordinary_port<1024||ordinary_port>65535)throw std::runtime_error("Owned ordinary UDP DNS fixture port invalid");plan.system_common_dns=true;plan.doh_url.clear();plan.runtime_system_dns={"127.0.0.1"};plan.runtime_system_dns_port=static_cast<unsigned short>(ordinary_port);}
        if(traffic_fixture){plan.cards[0].card_id="fixture-dns";plan.cards[1].card_id="fixture-dns";plan.cards[2].card_id="fixture-media";plan.cards[3].card_id="fixture-denied";}
        if(secure_split){
            // Separate owned DoT and DoQ loopback endpoints; ordinary DoH retained.
            const auto dot_port=std::stoul(argv[12]),doq_port=std::stoul(argv[13]);if(!dot_port||dot_port>65535||!doq_port||doq_port>65535||dot_port==doq_port)throw std::runtime_error("Invalid owned bridge ports");
            plan.smart_dns={{"alpha","127.0.0.1:"+std::to_string(dot_port),{"alpha.contour.test"},"dot"},{"beta","127.0.0.1:"+std::to_string(doq_port),{"beta.contour.test"},"doq"}};
        }
        if(custom_split){const auto dot_port=std::stoul(argv[12]);if(!dot_port||dot_port>65535)throw std::runtime_error("Invalid owned custom bridge port");plan.smart_dns={{"custom-dns-12345678-1234-1234-1234-123456789abc",endpoint.string(),{"alpha.contour.test"},"doh"},{"custom-dns-22345678-1234-1234-1234-123456789abc","tls://127.0.0.1:"+std::to_string(dot_port),{"beta.contour.test"},"dot"}};}
        if(combined){
            auto dpi_port=std::stoul(argv[12]),vless_port=std::stoul(argv[13]);if(!dpi_port||dpi_port>65535||!vless_port||vless_port>65535||dpi_port==vless_port||dpi_port==port||vless_port==port)throw std::runtime_error("Combined fixture requires separate local ports");
            // Test only: production tunnel configuration is unchanged. Test harness owns the real processes.
            const auto vless_uri="vless://"+utf8(argv[14])+"@127.0.0.1:"+std::to_string(vless_port);bool plaintext_rejected=false;try{(void)GatewayProfile::parse(vless_uri+"?security=none&type=tcp");}catch(const std::invalid_argument&){plaintext_rejected=true;}if(!plaintext_rejected)throw std::runtime_error("Unsafe plaintext VLESS unexpectedly accepted");
            auto server=GatewayProfile::parse(vless_uri+"?security=tls&type=tcp&sni=127.0.0.1");
            plan.cards.insert(plan.cards.end()-1,ProcessRouteCard{allowed,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(dpi_port)),{"dpi.contour.test"},true});
            plan.cards.insert(plan.cards.end()-1,ProcessRouteCard{allowed,server,{"server.contour.test"}});
            plan.cards.push_back(ProcessRouteCard{allowed,std::nullopt,{}}); // No direct fallback for any unrecognized fixture client traffic.
        }
    }else if(private_fixture){
        auto i2p_port=std::stoul(argv[10]);if(!i2p_port||i2p_port>65535||i2p_port==port)throw std::runtime_error("Invalid owned I2P fixture");
        plan.cards={{allowed,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(port)),{"onion"},true,{},"onion"},
                    {allowed,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(i2p_port)),{"i2p"},true,{},"i2p"},
                    {denied,std::nullopt,{}}};
    }else if(rotation||score){
        auto secondary=std::stoul(argv[10]);if(!secondary||secondary>65535||secondary==port)throw std::runtime_error("Invalid owned reserve fixture");
        ProcessRouteCard card{allowed,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(port)),{},false,{GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(secondary))}};
        card.rotation_seconds=rotation?600u:0u;card.score_best=score;card.card_id="fixture-card";plan.cards={card,{denied,std::nullopt,{}}};
    }else plan.cards={{allowed,GatewayProfile::parse((alternate?"socks4://fixture-user@127.0.0.1:":"socks5://127.0.0.1:")+std::to_string(port)),{},!alternate},{denied,std::nullopt,{}}};
    // All owned full-tunnel cases go through the disposable fixture entrance; it still starts the real alternate core when required.
    std::optional<Url> fixture_control;if(system_dns){fixture_control=Url::parse(utf8(argv[13]));if(!fixture_control->secure()||fixture_control->host!="127.0.0.1")throw std::runtime_error("Owned HTTPS control endpoint required");}
    auto physical_before=read_physical_route_network();if(split&&(!physical_before.ready||physical_before.other_route||physical_before.identity.empty()))throw std::runtime_error("Actual owned runner physical egress baseline unavailable");if(system_dns){const auto binding=read_system_dns_binding();if(binding.physical_identity!=physical_before.identity||binding.interface_alias.empty()||binding.peers.empty())throw std::runtime_error("Actual unique selected OS DNS inventory not confirmed");std::cout<<"SYSTEM_DNS_BINDING "<<binding.peers.size()<<" exact-selected-interface-before-mutation"<<std::endl;}Json saved_baseline;if(split)saved_baseline=capture_route_recovery_baseline(plan.guid);NativeTunnelRun run;run.start_full_fixture(std::filesystem::absolute(argv[1]),plan,std::filesystem::absolute(argv[8]),combined,traffic_fixture,fixture_control);
    for(int n=0;n<400&&run.poll()==TunnelRunPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if(system_loss){const auto phase=run.poll();const auto checks=run.rollback_status();const auto detail=run.error();if(phase!=TunnelRunPhase::error||detail.find("Ordinary HTTPS connectivity lost after Smart DNS")==std::string::npos||!run.rollback_confirmed()||!checks.value("core_exited",false)||!checks.value("adapter_absent",false)||!checks.value("routes_match",false)||!checks.value("dns_match",false)||!checks.value("wfp_match",false))throw std::runtime_error("Owned ordinary post-control loss did not trigger exact rollback: "+detail);
        std::cout<<"SYSTEM_DNS_CONTROL_ROLLBACK "<<detail<<"\nRECOVERY_BASELINE "<<saved_baseline.dump()<<"\nRECOVERY_STOP "<<checks.dump()<<"\n"<<std::endl;return 0;
    }
    if(run.poll()!=TunnelRunPhase::ready)throw std::runtime_error(run.error().empty()?"Default-route TUN not ready":run.error());
    if(split){auto physical_active=read_physical_route_network(plan.guid);if(!route_resume_same_physical(physical_before.identity,physical_active)){run.stop();throw std::runtime_error("Physical observation must exclude only exact owned tunnel GUID");}std::cout<<"PHYSICAL_EGRESS stable-exact-owned-guid-exclusion"<<std::endl;}
    // Only the existing owned split fixture samples the exact live GUID through the UI\x27s production read-only monitor.
    std::unique_ptr<NativeRouteMonitor> monitor;RouteMonitorSnapshot baseline;if(split){monitor=std::make_unique<NativeRouteMonitor>();monitor->select(plan.guid);for(int n=0;n<30&&!monitor->snapshot().available;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));baseline=monitor->snapshot();if(!baseline.available||!baseline.active){run.stop();throw std::runtime_error("Actual owned Wintun counter baseline unavailable");}}
    if(traffic_fixture){const auto sentinel=std::stoul(argv[12]);if(!sentinel||sentinel>65535||!run.verify_owned_metrics_fixture(static_cast<unsigned short>(sentinel)))throw std::runtime_error("Private owned metrics authentication or destination isolation failed");std::cout<<"TRAFFIC_PRIVATE authenticated-exact-destination-no-fallback"<<std::endl;}
    std::cout<<"READY"<<std::endl;
    // An independent local watchdog always stops the disposable full tunnel,
    // even if parent/runner connectivity is lost or its command never arrives.
    bool expected=false,bridge_loss=false;const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(secure_split||traffic_fixture?65:40);
    HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
    std::string last_telemetry,last_traffic;
    while(std::chrono::steady_clock::now()<until){
        if(split&&run.poll()!=TunnelRunPhase::ready)throw std::runtime_error(run.error().empty()?"Owned physical egress guard lost readiness":run.error());
        if(traffic_fixture){auto wire=encode_route_traffic(run.route_traffic());auto decoded=decode_route_traffic(wire);if(!decoded.empty()){if(decoded.size()!=2||decoded[0].card_ids!=std::vector<std::string>{"fixture-dns"}||decoded[1].card_ids!=std::vector<std::string>{"fixture-media"})throw std::runtime_error("Owned metrics exact card mapping lost");const auto receipt=wire.dump();if(receipt!=last_traffic){last_traffic=receipt;std::cout<<"TRAFFIC "<<receipt<<std::endl;}}}
        if(rotation||score){
            if(run.poll()!=TunnelRunPhase::ready)throw std::runtime_error(run.error().empty()?"Owned tunnel lost readiness":run.error());
            auto wire=encode_card_pool_telemetry(run.card_pool_telemetry());auto decoded=decode_card_pool_telemetry(wire);
            if(decoded.size()!=1||decoded[0].card_ids!=std::vector<std::string>{"fixture-card"}||decoded[0].count!=2||decoded[0].score_best!=score)throw std::runtime_error("Pool telemetry mapping lost");
            auto receipt=wire.dump();if(receipt!=last_telemetry){last_telemetry=receipt;std::cout<<"POOL "<<receipt<<std::endl;}
        }
        DWORD available=0;if(!PeekNamedPipe(input,nullptr,0,nullptr,&available,nullptr))break;
        if(available){std::string command;const bool read=static_cast<bool>(std::getline(std::cin,command));bridge_loss=read&&secure_split&&command=="KILL_DNS";expected=read&&(command=="STOP"||bridge_loss);break;}
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    bool monitor_ok=true;RouteMonitorSnapshot observed,stopped;
    auto measured_after_baseline=[&](const RouteMonitorSnapshot& sample){return sample.active&&sample.available&&(sample.total_rx>baseline.total_rx||sample.total_tx>baseline.total_tx)&&std::any_of(sample.points.begin(),sample.points.end(),[&](const auto& point){return point.time_ms>baseline.last_ms&&((point.rx_per_sec&&*point.rx_per_sec>0)||(point.tx_per_sec&&*point.tx_per_sec>0));});};
    if(monitor){for(int n=0;n<35;++n){observed=monitor->snapshot();if(measured_after_baseline(observed))break;std::this_thread::sleep_for(std::chrono::milliseconds(100));}monitor_ok=measured_after_baseline(observed);monitor->select("");stopped=monitor->snapshot();monitor_ok=monitor_ok&&!stopped.active&&!stopped.available&&stopped.total_rx>=observed.total_rx&&stopped.total_tx>=observed.total_tx;}
    if(bridge_loss){auto pid=run.terminate_owned_dns_fixture();if(!pid||run.poll()!=TunnelRunPhase::error||run.error().find("Owned protected DNS bridge disconnected")==std::string::npos||!run.rollback_confirmed())throw std::runtime_error("Owned DNS bridge loss not detected and restored");std::cout<<"DNS_BRIDGE_LOSS "<<pid<<" restored"<<std::endl;}
    if(!run.stop())throw std::runtime_error(run.error());
    if(split){const auto checks=run.rollback_status();if(secure_split&&!checks.value("dns_bridges_exited",false))throw std::runtime_error("Owned protected DNS bridge exits not confirmed");if(!run.rollback_confirmed()||!checks.value("core_exited",false)||!checks.value("adapter_absent",false)||!checks.value("routes_match",false)||!checks.value("dns_match",false)||!checks.value("wfp_match",false))throw std::runtime_error("Actual native rollback did not verify every baseline component");std::cout<<"RECOVERY_BASELINE "<<saved_baseline.dump()<<std::endl;std::cout<<"RECOVERY_STOP "<<checks.dump()<<std::endl;}
    if(monitor){std::this_thread::sleep_for(std::chrono::milliseconds(1100));const auto later=monitor->snapshot();monitor_ok=monitor_ok&&!later.active&&later.total_rx==stopped.total_rx&&later.total_tx==stopped.total_tx;if(monitor_ok)std::cout<<"MONITOR "<<baseline.total_rx<<" "<<baseline.total_tx<<" "<<observed.total_rx<<" "<<observed.total_tx<<" "<<observed.points.size()<<std::endl;}
    if(!monitor_ok)throw std::runtime_error("Actual Wintun monitor did not observe post-baseline traffic while owned split fixture ran, or preserve stopped snapshot");
    if(!run.card_pool_telemetry().empty())throw std::runtime_error("Card pool telemetry survived stop");if(traffic_fixture){if(!run.route_traffic().empty()||!run.owned_metrics_fixture_closed())throw std::runtime_error("Private metrics listener or data survived verified stop");std::cout<<"TRAFFIC_CLOSED exact-listener-absent-and-no-snapshot"<<std::endl;}
    if(!expected)throw std::runtime_error("Full tunnel watchdog stopped fixture without parent stop");
    std::cout<<"STOPPED"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"FAIL full tunnel: "<<e.what()<<std::endl;return 1;}}
