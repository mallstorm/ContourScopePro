#include "loopback.hpp"
#include "resource_memory.hpp"
#include "../src/native_os_win.hpp"
#include "contour/gateway_win.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/route_check_scope.hpp"
#include "contour/platform.hpp"
#include <iostream>
#include <filesystem>
#include <vector>
#include <set>
using namespace contour;
namespace {
void require(bool v,const char* error){if(!v)throw std::runtime_error(error);}
struct Sock {SOCKET handle=INVALID_SOCKET;~Sock(){if(handle!=INVALID_SOCKET)closesocket(handle);}};
void send_all(SOCKET s,const std::vector<unsigned char>& b){std::size_t n=0;while(n<b.size()){int r=send(s,reinterpret_cast<const char*>(b.data()+n),static_cast<int>(b.size()-n),0);require(r>0,"SOCKS send");n+=r;}}
std::vector<unsigned char> receive(SOCKET s,std::size_t n){std::vector<unsigned char> b(n);std::size_t k=0;while(k<n){int r=recv(s,reinterpret_cast<char*>(b.data()+k),static_cast<int>(n-k),0);require(r>0,"SOCKS read");k+=r;}return b;}
void connect_local(Sock& s,unsigned short port){s.handle=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);require(s.handle!=INVALID_SOCKET,"socket");DWORD ms=3000;setsockopt(s.handle,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));setsockopt(s.handle,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);require(connect(s.handle,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0,"connect SOCKS");}
void ready(NativeGateway& core){for(int n=0;n<100;++n){auto state=core.poll();if(state==GatewayPhase::listening)return;if(state==GatewayPhase::error)throw std::runtime_error(core.error());std::this_thread::sleep_for(std::chrono::milliseconds(100));}throw std::runtime_error("Xray listener timeout");}
void check_gateway(NativeGateway& core,unsigned short target){
    {Sock s;connect_local(s,core.port());send_all(s.handle,{5,1,0});require(receive(s.handle,2)==std::vector<unsigned char>({5,255}),"Unauthenticated SOCKS accepted");}
    Sock s;connect_local(s,core.port());send_all(s.handle,{5,1,2});require(receive(s.handle,2)==std::vector<unsigned char>({5,2}),"SOCKS auth negotiation");
    const auto u=core.user(),p=core.password();std::vector<unsigned char> auth{1,static_cast<unsigned char>(u.size())};auth.insert(auth.end(),u.begin(),u.end());auth.push_back(static_cast<unsigned char>(p.size()));auth.insert(auth.end(),p.begin(),p.end());send_all(s.handle,auth);require(receive(s.handle,2)==std::vector<unsigned char>({1,0}),"SOCKS auth");
    send_all(s.handle,{5,1,0,1,127,0,0,1,static_cast<unsigned char>(target>>8),static_cast<unsigned char>(target&255)});auto response=receive(s.handle,4);require(response[1]==0,"SOCKS connect rejected");if(response[3]==1)receive(s.handle,6);else if(response[3]==4)receive(s.handle,18);else if(response[3]==3){auto n=receive(s.handle,1);receive(s.handle,n[0]+2);}else throw std::runtime_error("SOCKS addr type");
    std::string request="GET /200 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";send_all(s.handle,std::vector<unsigned char>(request.begin(),request.end()));std::string reply;char buffer[2048];for(int i=0;i<8;++i){auto n=recv(s.handle,buffer,sizeof(buffer),0);if(n<=0)break;reply.append(buffer,n);}require(reply.find("HTTP/1.1 200")!=std::string::npos&&reply.find("status: ready.*")!=std::string::npos,"Actual HTTP response absent");
}
void check_dpi_http(unsigned short port,unsigned short target_port){
    Sock direct;connect_local(direct,port);send_all(direct.handle,{5,1,0});
    require(receive(direct.handle,2)==std::vector<unsigned char>({5,0}),"DPI SOCKS5 negotiation");
    auto target=target_port;
    send_all(direct.handle,{5,1,0,1,127,0,0,1,static_cast<unsigned char>(target>>8),static_cast<unsigned char>(target&255)});
    auto response=receive(direct.handle,4);require(response[1]==0,"DPI connect rejected");
    if(response[3]==1)receive(direct.handle,6);else if(response[3]==4)receive(direct.handle,18);else if(response[3]==3){auto len=receive(direct.handle,1);receive(direct.handle,len[0]+2);}else throw std::runtime_error("DPI address type");
    std::string request="GET /200 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
    send_all(direct.handle,std::vector<unsigned char>(request.begin(),request.end()));std::string reply;char buffer[2048];
    for(int i=0;i<8;++i){auto n=recv(direct.handle,buffer,sizeof(buffer),0);if(n<=0)break;reply.append(buffer,n);}
    require(reply.find("HTTP/1.1 200")!=std::string::npos&&reply.find("status: ready.*")!=std::string::npos,"Direct DPI actual HTTP response absent");
}
}
int wmain(int argc,wchar_t** argv){try{
    require(native_modern_core_known_unsupported(NativeWindowsVersion{6,3,9600})&&native_modern_core_known_unsupported(NativeWindowsVersion{6,2,9200}),"Old server Go-core gate");
    require(!native_modern_core_known_unsupported(NativeWindowsVersion{10,0,14393})&&!native_modern_core_known_unsupported(std::nullopt),"New/unknown OS must not falsely deny launch");
    require(native_modern_core_error(NativeWindowsVersion{6,3,9600}).find("6.3")!=std::string::npos&&native_modern_core_error(NativeWindowsVersion{10,0,20348}).empty(),"Accurate compatibility detail");
    auto host_os=native_windows_version();require(host_os.has_value(),"Hosted Windows version did not resolve");
    for(const std::string service:{"YouTube","Telegram","Discord"}){auto quick=dpi_service_targets(service,false),full=dpi_service_targets(service,true);std::set<std::string> hosts;for(const auto& rule:full)require(hosts.insert(Url::parse(rule.url).host).second,"DPI full targets duplicate host");require(quick.size()==2&&full.size()>=5&&Url::parse(quick[0].url).host!=Url::parse(quick[1].url).host&&!quick[0].transport_only&&!quick[1].transport_only&&quick[0].payload!=DpiPayloadKind::none&&quick[1].payload!=DpiPayloadKind::none&&quick[0].expected_http==200&&quick[1].expected_http==200,"DPI independent named targets and distinct criteria missing");for(const auto& rule:dpi_control_targets(true))require(!hosts.contains(Url::parse(rule.url).host)&&rule.expected_http==204&&!rule.transport_only,"DPI controls overlap target or are not exact");}
    require(dpi_optional_transport_required(0)==0&&dpi_optional_transport_required(3)==2&&dpi_optional_transport_required(6)==3,"DPI optional transport threshold");require(dpi_two_rounds_confirmed(true,true,true,true,true)&&!dpi_two_rounds_confirmed(true,false,true,true,true)&&!dpi_two_rounds_confirmed(true,true,true,false,true)&&!dpi_two_rounds_confirmed(true,true,true,true,false),"DPI auto selection one-round/failed-control/incomplete rejection");
    if(argc==5&&std::wstring(argv[1])==L"--dpi-https"){
        NativeDpi dpi;auto module=std::filesystem::absolute(argv[2]);auto target=Url::parse(utf8(argv[3]));
        require(target.secure(),"Standalone DPI TLS fixture requires HTTPS");
        dpi.start(module);for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(dpi.poll()==GatewayPhase::listening,dpi.error().c_str());
        auto binding=dpi.probe_binding();require(binding&&binding->valid()&&!binding->requires_authentication(),"Native DPI owned binding unavailable");
        auto result=probe_gateway_binding(*binding,target,200,"c29ja3M1");
        const auto expected=std::wstring(argv[4]);
        if(expected==L"reject"){require(result.state!=ProfileHealthState::reachable&&result.http_code==0,"Untrusted DPI TLS accepted");require(probe_gateway_dpi_target(*binding,{target.string(),0,"",true}).state!=ProfileHealthState::reachable,"Untrusted transport-only DPI TLS accepted");}
        else {require(expected==L"success","Invalid TLS fixture mode");require(result.state==ProfileHealthState::reachable&&result.http_code==200,result.detail.c_str());const auto content=probe_gateway_dpi_target(*binding,{target.string(),200,"c29ja3M1",false});require(content.state==ProfileHealthState::reachable&&content.http_code==200,"Actual named DPI HTTP criterion missing");for(int round=0;round<2;++round){const auto home=probe_gateway_dpi_target(*binding,{target.origin()+"/dpi-home",200,"Owned DPI",false,DpiPayloadKind::html,512});const auto asset=probe_gateway_dpi_target(*binding,{target.origin()+"/dpi-asset",200,"",false,DpiPayloadKind::png,128});const auto jpeg=probe_gateway_dpi_target(*binding,{target.origin()+"/dpi-jpeg",200,"",false,DpiPayloadKind::jpeg,512});require(home.state==ProfileHealthState::reachable&&asset.state==ProfileHealthState::reachable&&jpeg.state==ProfileHealthState::reachable,"Actual bounded homepage/PNG/JPEG GET proof absent");}const auto wrong_media=probe_gateway_dpi_target(*binding,{target.origin()+"/dpi-asset-wrong",200,"",false,DpiPayloadKind::png,128});require(wrong_media.state==ProfileHealthState::unexpected_http&&wrong_media.http_code==200,"Wrong media MIME falsely accepted");for(const char* suffix:{"/dpi-jpeg-wrong-mime","/dpi-jpeg-invalid"}){auto bad_jpeg=probe_gateway_dpi_target(*binding,{target.origin()+suffix,200,"",false,DpiPayloadKind::jpeg,512});require(bad_jpeg.state==ProfileHealthState::unexpected_http&&bad_jpeg.http_code==200,"Invalid JPEG or MIME falsely accepted");}const auto empty=probe_gateway_dpi_target(*binding,{target.origin()+"/dpi-empty",200,"Owned DPI",false,DpiPayloadKind::html,512});require(empty.state!=ProfileHealthState::reachable&&empty.http_code==204,"Empty HTTP204 falsely accepted as content");const auto transport=probe_gateway_dpi_target(*binding,{target.string(),0,"",true});require(transport.state==ProfileHealthState::reachable&&transport.http_code==404&&transport.stages.target_tls.state==ProfileStageState::confirmed&&transport.stages.target_http.state==ProfileStageState::confirmed,"Actual TLS+404 transport-only DPI receipt missing");require(content.stages.expected_http==200&&transport.stages.expected_http==0,"Transport-only HTTP was treated as content criterion");const auto observed=route_check_http(transport.stages.target_tls.state==ProfileStageState::confirmed&&transport.stages.target_http.state==ProfileStageState::confirmed,transport.http_code);const auto content_observed=route_check_http(content.stages.target_tls.state==ProfileStageState::confirmed&&content.stages.target_http.state==ProfileStageState::confirmed,content.http_code);require(observed.response&&!observed.successful&&content_observed.response&&content_observed.successful,"Routing check policy confused actual owned DPI404/200");std::cout<<"PASS actual owned DPI HTTP response vs 2xx/3xx Routing check policy\n";LoopbackFixture control;auto control_result=probe_gateway_binding(*binding,Url::parse(control.url("/200")),200,"status: ready.*");const auto row=summarize_service_receipt({result},1,{control_result},1,false);require(control.requests.load()==1&&row.passed&&row.complete&&row.local_tcp==1&&row.tls==1&&row.reachable==1&&row.http_codes=="200"&&row.control_ok==1,"DPI actual strict HTTPS service stage receipt differs");}
        dpi.stop();require(!binding->valid(),"Stopped DPI TLS binding still valid");
        std::cout<<"PASS direct native DPI TLS "<<(expected==L"success"?"trusted":"untrusted rejected")<<"\n";return 0;
    }
    if(argc==3&&std::wstring(argv[1])==L"--dpi-only"){
        LoopbackFixture fixture;NativeDpi dpi;auto module=std::filesystem::absolute(argv[2]);
        dpi.start(module);
        for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(dpi.poll()==GatewayPhase::listening,dpi.error().c_str());
        const auto port=dpi.port();check_dpi_http(port,fixture.port);
        auto binding=dpi.probe_binding();require(binding&&binding->valid()&&!binding->requires_authentication(),"Direct owned DPI binding unavailable");
        const auto target=Url::parse(fixture.url());auto before=fixture.requests.load();
        auto measured=probe_gateway_binding(*binding,target,200,"status: ready.*");
        require(measured.state==ProfileHealthState::reachable&&fixture.requests.load()==before+1,"Native curl through independent DPI failed");
        auto refused=probe_gateway_binding(*binding,Url::parse(fixture.url("/403")),200);require(refused.state==ProfileHealthState::unexpected_http,"Direct DPI HTTP error falsely passed");LoopbackFixture control;auto control_good=probe_gateway_binding(*binding,Url::parse(control.url("/200")),200,"status: ready.*");auto control_bad=probe_gateway_binding(*binding,Url::parse(control.url("/403")),200);auto summary=summarize_service_receipt({measured,refused},2,{control_good},1,false);require(control.requests.load()==2&&summary.complete&&!summary.passed&&summary.local_tcp==2&&summary.tls==0&&summary.reachable==1&&summary.control_ok==1&&summary.http_codes=="200/403","Native DPI real per-service stage receipt differs");auto control_failure=summarize_service_receipt({measured},1,{control_bad},1,false);require(control_failure.complete&&!control_failure.passed&&control_failure.reachable==1&&control_failure.control_ok==0,"Failed independent control accepted an otherwise reachable service");require(service_receipt_current(binding->valid(),"owned-test-network","owned-test-network",1,1),"Valid owned DPI proof rejected");
        require(probe_gateway_binding(*binding,target,200,"missing-marker").state==ProfileHealthState::unexpected_http,"Direct DPI marker mismatch falsely passed");
        std::stop_source cancelled;cancelled.request_stop();before=fixture.requests.load();
        require(probe_gateway_binding(*binding,target,200,{},cancelled.get_token()).state==ProfileHealthState::cancelled&&fixture.requests==before,"Direct DPI cancellation contacted target");
        dpi.stop();require(dpi.poll()==GatewayPhase::off,"Standalone DPI stop failed");
        before=fixture.requests.load();require(!binding->valid()&&probe_gateway_binding(*binding,target,200).state!=ProfileHealthState::reachable&&fixture.requests==before,"Stopped DPI binding allowed direct fallback");require(!service_receipt_current(binding->valid(),"owned-test-network","owned-test-network",1,1),"Stopped native DPI receipt falsely current");
        bool closed=false;try{Sock socket;connect_local(socket,port);}catch(...){closed=true;}require(closed,"Standalone DPI listener remained");
        dpi.start(module.parent_path()/L"missing.exe");require(dpi.poll()==GatewayPhase::error,"Missing standalone DPI accepted");
        std::cout<<"PASS standalone supervised ByeDPI owned HTTP/stop without launching Xray or sing-box\n";return 0;
    }
    require(host_os->major>=10,"Hosted Windows cannot run current Go-core fixtures");
    require(argc==2||argc==3||argc==5,"Xray path and optional native DPI path or alternate fixture");LoopbackFixture fixture;NativeGateway a,b;auto path=std::filesystem::absolute(argv[1]);
    if(argc==5){
        require(std::wstring(argv[2])==L"--singbox","Unknown fixture mode");
        const auto remote=std::stoul(argv[3]),target=std::stoul(argv[4]);require(remote>0&&remote<=65535&&target>0&&target<=65535,"Invalid fixture port");
        a.start(path,GatewayProfile::parse("socks4://fixture-user@127.0.0.1:"+std::to_string(remote)));ready(a);check_gateway(a,static_cast<unsigned short>(target));
        auto old=a.port();a.stop();require(a.poll()==GatewayPhase::off,"Alternate stop failed");
        bool stopped=false;try{Sock s;connect_local(s,old);}catch(...){stopped=true;}require(stopped,"Alternate listener remains after stop");
        std::cout<<"PASS supervised native sing-box, authenticated real SOCKS4 TCP and stop\n";return 0;
    }
    a.start(path,GatewayProfile::parse("direct"));ready(a);check_gateway(a,fixture.port);
    b.start(path,GatewayProfile::parse("socks5://"+a.user()+":"+a.password()+"@127.0.0.1:"+std::to_string(a.port())));ready(b);check_gateway(b,fixture.port);
    a.stop();require(a.poll()==GatewayPhase::off,"Stop failed");
    bool failed=false;try{check_gateway(b,fixture.port);}catch(...){failed=true;}require(failed,"Upstream outage silently fell back");
    b.stop();require(b.poll()==GatewayPhase::off,"Second stop failed");
    b.start(path.parent_path()/L"missing.exe",GatewayProfile::parse("direct"));require(b.poll()==GatewayPhase::error,"Missing core accepted");
    if(argc==3){
        std::cout<<"Starting supervised DPI direct and chained fixtures\n"<<std::flush;
        NativeDpi dpi;auto module=std::filesystem::absolute(argv[2]);
        dpi.start(module);
        for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(dpi.poll()==GatewayPhase::listening,dpi.error().c_str());
        auto port=dpi.port();
        check_dpi_http(port,fixture.port);
        std::cout<<"PASS direct supervisor HTTP, testing Xray chain\n"<<std::flush;
        b.start(path,GatewayProfile::parse("socks5://127.0.0.1:"+std::to_string(port)));ready(b);check_gateway(b,fixture.port);
        {
            auto xray=memory_owned_child(GetCurrentProcessId(),path);
            auto byedpi=memory_owned_child(GetCurrentProcessId(),module);
            Json samples=Json::array();
            for(int n=0;n<8;++n){
                check_gateway(b,fixture.port);
                samples.push_back({{"xray",memory_sample(xray.handle)},{"byedpi",memory_sample(byedpi.handle)}});
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
            save_memory_receipt(std::filesystem::current_path()/L"resource-memory-gateway.json",{{"phase","owned-http-after-each-sequential-xray-byedpi-request"},{"requests",8},{"samples",samples}});
        }

        dpi.stop();require(dpi.poll()==GatewayPhase::off,"DPI stop failed");
        bool stopped=false;try{Sock socket;connect_local(socket,port);}catch(...){stopped=true;}require(stopped,"DPI listener remains after stop");
        bool fallback=false;try{check_gateway(b,fixture.port);}catch(...){fallback=true;}require(fallback,"DPI outage silently fell back");
        b.stop();
        {auto presets=dpi_strategies();require(presets.size()==32,"Expected all 32 Windows presets");std::set<std::wstring> unique;for(const auto& [strategy,name]:presets)require(unique.insert(dpi_arguments(dpi_options(strategy))).second,"Duplicate Windows DPI command");}
        std::cout<<"PASS Xray chain and supervised stop; starting all 32 owned preset listeners\n"<<std::flush;
        unsigned preset_index=0;
        for(const auto& [strategy,name]:dpi_strategies()){
            const auto began=std::chrono::steady_clock::now();std::cout<<"START DPI preset "<<++preset_index<<"/32 "<<name<<"\n"<<std::flush;
            dpi.start(module,strategy);
            for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if(dpi.poll()!=GatewayPhase::listening)throw std::runtime_error("Preset "+name+": "+dpi.error());
            const auto listening=std::chrono::steady_clock::now();
            auto binding=dpi.probe_binding();require(binding&&binding->valid(),"Preset owned SOCKS listener not confirmed");
            auto child=memory_owned_child(GetCurrentProcessId(),module);require(WaitForSingleObject(child.handle,0)==WAIT_TIMEOUT,"Preset exact child not live");
            auto candidate=dpi.port();const auto stopping=std::chrono::steady_clock::now();dpi.stop();
            require(WaitForSingleObject(child.handle,0)==WAIT_OBJECT_0&&!binding->valid()&&dpi.poll()==GatewayPhase::off,"Preset exact child or owned lease remained after stop");
            bool closed=false;try{Sock socket;connect_local(socket,candidate);}catch(...){closed=true;}require(closed,"Strategy listener remains after stop");
            const auto ended=std::chrono::steady_clock::now();const auto start_ms=std::chrono::duration_cast<std::chrono::milliseconds>(listening-began).count(),stop_ms=std::chrono::duration_cast<std::chrono::milliseconds>(ended-stopping).count();
            std::cout<<"PASS DPI preset "<<preset_index<<"/32 "<<name<<" live SOCKS, exact child exited, lease invalid and port closed; start_ms="<<start_ms<<" stop_ms="<<stop_ms<<"\n"<<std::flush;
            require(start_ms<=15000&&stop_ms<=3000,"Individual preset lifecycle exceeded bound");
        }require(preset_index==32,"Not all 32 presets executed");
        std::cout<<"PASS 32 native owned preset lifecycle receipts; testing constructor and untreated control\n"<<std::flush;
        dpi.start(path);require(dpi.poll()==GatewayPhase::error,"Wrong executable accepted as DPI");
        const DpiOptions custom{"2+s","1+s","3+s"};
        require(dpi_arguments(custom)==L" --tlsrec 1+s --split 2+s --disorder 3+s","Typed constructor output mismatch");
        for(const auto& bad:std::vector<DpiOptions>{{},{"1 --port 8000",{},{}},{"1\" --ip 0.0.0.0",{},{}},{"-4097",{},{}},{"4097",{},{}},{"1+q",{},{}},{"1+s\r\n",{},{}},{"0",{},{}},{"-0",{},{}},{"--1",{},{}},{"1:0",{},{}},{},{{},"--daemon",{}}}){
            bool rejected=false;try{(void)dpi_arguments(bad);}catch(const std::invalid_argument&){rejected=true;}require(rejected,"Unsafe DPI constructor option accepted");
        }
        require(dpi_arguments(DpiOptions{"-1",{}, {}})==L" --split -1","Supported negative position rejected");
        const auto advanced=parse_dpi_arguments("-s0+sm --tlsrec=1+h -q3+s -K t,h -M h,d,r");
        require(dpi_arguments(advanced)==L" --tlsrec 1+h --split 0+sm --disoob 3+s --proto t,h --mod-http h,d,r","Android line normalization failed");
        require(dpi_options_from_json(dpi_options_json(advanced))==advanced,"Advanced option persistence roundtrip failed");
        for(const std::string line:{"--ip 0.0.0.0","-p1080","--daemon","--drop-sack","--md5sig","-F","--hosts secret.txt","--split 1+h --split 2+s","-s1+q","-s1 --port 1080","-s1 --mod-http h,x","-s1 --fake-sni bad/host","--fake 1 --ttl 99","--oob 1 --oob-data !"}){
            bool rejected=false;try{(void)parse_dpi_arguments(line);}catch(const std::invalid_argument&){rejected=true;}require(rejected,"Unsafe/unsupported Android line accepted");
        }
        for(const std::string line:{"-s-1","-o3+s -ea -Kt,h","-q3+s","-d1 -f-1 -t8 -nexample.com","-s1 -Mh,d,r -m3"}){
            auto options=parse_dpi_arguments(line);dpi.start(module,options);for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));require(dpi.poll()==GatewayPhase::listening,dpi.error().c_str());auto binding=dpi.probe_binding();require(binding&&binding->valid(),"Advanced Windows module listener not confirmed");dpi.stop();require(!binding->valid(),"Advanced listener lease remained");
        }
        DpiOptions untreated;untreated.passthrough=true;require(dpi_arguments(untreated).empty()&&dpi_options_from_json(dpi_options_json(untreated))==untreated,"Explicit untreated control options invalid");dpi.start(module,untreated);for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));require(dpi.poll()==GatewayPhase::listening,"Untreated control listener absent");check_dpi_http(dpi.port(),fixture.port);dpi.stop();
        dpi.start(module,custom);for(int n=0;n<100&&dpi.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(dpi.poll()==GatewayPhase::listening,dpi.error().c_str());auto custom_port=dpi.port();auto custom_binding=dpi.probe_binding();require(custom_binding&&custom_binding->valid(),"Custom DPI listener ownership missing");check_dpi_http(custom_port,fixture.port);dpi.stop();require(!custom_binding->valid()&&dpi.poll()==GatewayPhase::off,"Custom DPI stop failed");bool custom_closed=false;try{Sock socket;connect_local(socket,custom_port);}catch(...){custom_closed=true;}require(custom_closed,"Custom DPI listener remained");
        std::cout<<"PASS all 32 Windows DPI presets launch, handshake and stop; public strategy efficacy not claimed\n";
        std::cout<<"PASS supervised native DPI, actual HTTP via authenticated Xray upstream, stop, no fallback, wrong executable rejected\n";
    }
    std::cout<<"PASS authenticated loopback, real HTTP through two Xray processes, no fallback, stop, missing core\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL gateway: "<<e.what()<<"\n";return 1;}}
