#include "loopback.hpp"
#include "contour/platform.hpp"
#include "contour/component_audit_win.hpp"
#include <fstream>
#include "contour/lan_win.hpp"
#include "contour/batch.hpp"
#include <iostream>
#include <algorithm>
#include <stdexcept>
using namespace contour;
int main() {
 try {
    LoopbackFixture fixture;int checks=0;
    const auto audit_dir=std::filesystem::temp_directory_path()/(L"ContourComponentAudit-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));if(!std::filesystem::create_directory(audit_dir))throw std::runtime_error("Owned component audit fixture directory already exists");
    struct CleanupAudit {std::filesystem::path p;~CleanupAudit(){std::error_code e;std::filesystem::remove_all(p,e);}} cleanup_audit{audit_dir};
    const auto module_file=audit_dir/L"owned-fixture.bin";{std::ofstream f(module_file,std::ios::binary);f<<"abc";}

    auto require=[&](bool ok,const std::string& label){++checks;if(!ok)throw std::runtime_error(label);};
    const std::string expected="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";const auto checked=audit_component_file(module_file,expected);
    if(checked.state!=ComponentAuditState::matched||!checked.identity){wchar_t expanded[32768]{},final[32768]{};auto length=GetLongPathNameW(module_file.c_str(),expanded,32768);auto handle=CreateFileW(module_file.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);auto got=handle==INVALID_HANDLE_VALUE?0:GetFinalPathNameByHandleW(handle,final,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);std::wcerr<<L"Owned path expected="<<module_file.wstring()<<L" expanded="<<(length&&length<32768?expanded:L"<unavailable>")<<L" final="<<(got&&got<32768?final:L"<unavailable>")<<L"\n";}
    require(checked.state==ComponentAuditState::matched&&checked.observed_sha==expected&&checked.identity&&checked.identity->size==3&&component_file_identity(module_file)==checked.identity&&!checked.observed_at.empty(),"Actual local component SHA and file identity: "+component_audit_label(checked.state)+" path="+module_file.string()+" identity="+(checked.identity?std::to_string(checked.identity->size):"absent")+" observed="+checked.observed_sha);
    require(audit_component_file(std::filesystem::path(module_file.generic_wstring()),expected).state==ComponentAuditState::matched,"Existing local path accepts mixed separator spelling without changing identity");
    wchar_t short_name[32768]{};const auto short_size=GetShortPathNameW(module_file.c_str(),short_name,32768);if(short_size&&short_size<32768){const auto short_result=audit_component_file(short_name,expected);require(short_result.state==ComponentAuditState::matched&&short_result.identity==checked.identity,"Existing local 8.3 alias must match the same opened file identity");std::cout<<"Existing short-path identity checked; distinct spelling="<<(std::filesystem::path(short_name)!=module_file)<<"\n";}else std::cout<<"Short-path alias unavailable on fixture volume\n";
    {std::ofstream f(module_file,std::ios::binary|std::ios::trunc);f<<"abcd";}const auto altered=audit_component_file(module_file,expected);require(altered.state==ComponentAuditState::mismatch&&altered.identity&&altered.identity!=checked.identity&&altered.observed_sha!=expected,"Modified local file mismatch/previous identity stale");
    require(audit_component_file(module_file,"").state==ComponentAuditState::unverified&&audit_component_file(audit_dir/L"absent.bin",expected).state==ComponentAuditState::missing,"Missing pin or file not falsely verified");
    std::stop_source skip_audit;skip_audit.request_stop();require(audit_component_file(module_file,expected,skip_audit.get_token()).state==ComponentAuditState::cancelled,"Audit pre-cancel");
    require(audit_component_file(L"\\\\invalid-host\\share\\fixture.bin",expected).state==ComponentAuditState::unreadable,"Remote path rejected before file access");
    require(audit_component_file(audit_dir/L"OWNED-FIXTURE.BIN",altered.observed_sha).state==ComponentAuditState::matched,"Case-insensitive normalized local path proof");
    require(audit_component_file(audit_dir/L"owned-fixture.bin:alternate",expected).state==ComponentAuditState::unreadable,"Raw ADS alias rejected before normalization");
    require(audit_component_file(audit_dir/L"owned-fixture.bin.",expected).state==ComponentAuditState::unreadable,"Raw trailing dot alias rejected before normalization");
    require(audit_component_file(audit_dir/L"owned-fixture.bin ",expected).state==ComponentAuditState::unreadable,"Raw trailing space alias rejected before normalization");
    require(audit_component_file(audit_dir/L"."/L"owned-fixture.bin",expected).state==ComponentAuditState::unreadable&&audit_component_file(audit_dir/L"sub"/L".."/L"owned-fixture.bin",expected).state==ComponentAuditState::unreadable,"Audit requires concrete non-traversal path spelling");
    const auto data_dir=audit_dir/L"Data",app_dir=audit_dir/L"App";std::filesystem::create_directory(data_dir);std::filesystem::create_directory(app_dir);std::filesystem::create_directory(app_dir/L"Modules");{std::ofstream f(data_dir/L"contour.sqlite3",std::ios::binary);f<<"owned db fixture";}{std::ofstream f(app_dir/L"Modules"/L"modules.json",std::ios::binary);f<<"owned module fixture";}
    require(safe_project_export_destination(audit_dir/L"safe.json",data_dir,app_dir),"Separate owned local JSON export path denied");
    require(!safe_project_export_destination(data_dir/L"contour.sqlite3",data_dir,app_dir)&&!safe_project_export_destination(data_dir/L"contour.sqlite3-wal",data_dir,app_dir)&&!safe_project_export_destination(data_dir/L"contour.sqlite3-shm",data_dir,app_dir)&&!safe_project_export_destination(app_dir/L"Contour.exe",data_dir,app_dir)&&!safe_project_export_destination(app_dir/L"Modules"/L"modules.json",data_dir,app_dir),"Source-critical DB/app/module overwrite accepted");
    const auto alias=audit_dir/L"db-alias.json";require(CreateHardLinkW(alias.c_str(),(data_dir/L"contour.sqlite3").c_str(),nullptr)!=FALSE,"Owned NTFS hardlink fixture unavailable");require(!safe_project_export_destination(alias,data_dir,app_dir),"Active DB hardlink alias accepted");const auto redirect=audit_dir/L"redirected";BOOL symlink=CreateSymbolicLinkW(redirect.c_str(),app_dir.c_str(),SYMBOLIC_LINK_FLAG_DIRECTORY);if(symlink){require(audit_component_file(redirect/L"Modules"/L"modules.json",expected).state==ComponentAuditState::unreadable&&!safe_project_export_destination(redirect/L"other.json",data_dir,app_dir),"Intermediate reparse redirect accepted");require(RemoveDirectoryW(redirect.c_str())!=FALSE,"Owned directory link cleanup");}else std::cout<<"Owned reparse fixture not available: "<<GetLastError()<<"\n";
    require(!safe_project_export_destination(audit_dir/L"file.json:stream",data_dir,app_dir)&&!safe_project_export_destination(audit_dir/L"file.json.",data_dir,app_dir)&&!safe_project_export_destination(L"\\\\invalid-host\\share\\file.json",data_dir,app_dir),"ADS/trailing/remote export path accepted");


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
    SOCKET guided_listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);require(guided_listener!=INVALID_SOCKET,"Owned guided denial socket");CloseReserved guided_owner{guided_listener};
    sockaddr_in guided_addr{};guided_addr.sin_family=AF_INET;guided_addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);require(bind(guided_listener,reinterpret_cast<sockaddr*>(&guided_addr),sizeof(guided_addr))==0&&listen(guided_listener,1)==0,"Owned guided denial listener");int guided_size=sizeof(guided_addr);require(getsockname(guided_listener,reinterpret_cast<sockaddr*>(&guided_addr),&guided_size)==0,"Owned guided denial address");
    LanScope denied_scope{"owned stale","192.168.188.13",24,1};denied_scope.guid="{owned-fixture-not-a-real-interface}";denied_scope.hardware=true;
    auto denied_guided=diagnose_ports("127.0.0.1",{ntohs(guided_addr.sin_port)},"owned loopback rejection",{}, {},denied_scope);
    fd_set no_connect;FD_ZERO(&no_connect);FD_SET(guided_listener,&no_connect);timeval wait{0,200000};require(denied_guided.state==TaskState::failed&&denied_guided.units_done==0&&select(0,&no_connect,nullptr,nullptr,&wait)==0,"Guided stale/foreign scope made a TCP connection");
    std::cout<<"PASS actual owned listener received no TCP when guided scope/target mismatch\n";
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
