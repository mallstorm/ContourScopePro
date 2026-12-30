#include "loopback.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/scanner_rating_win.hpp"
#include "contour/source_incremental_runtime.hpp"
#include "contour/subscription_win.hpp"
#include "contour/profiles_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
#include <fstream>
#include <thread>
#include <atomic>
#include <chrono>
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
        auto direct_control_url=Url::parse("https://127.0.0.1:"+std::to_string(url("/pair-204").port)+"/control-204");ScannerRatingScope measured_scope{scanner_observed_network(),scanner_scope_digest(url("/pair-204").string()+"|"+url("/pair-503").string()+"|204")};ScanControl before;if(mode!=L"reject"){before=probe_scan_controls_fixture(direct_control_url,direct_control_url);need(scanner_control_ok(before),"Independent owned control before scanner rating");}
        const auto started_utc=incremental_now_utc();const auto started_mono=std::chrono::steady_clock::now();
        ProfileHealth good;auto actual_dispatch=dispatch_source_lanes({0},{},1,1,{}, {},[&](std::size_t i,bool){need(i==0,"Exact owned plan index");good=scan_source_profile_fixture(exe,profile,url("/pair-204"),url("/pair-503"));});
        need(actual_dispatch.completed==1,"Actual owned source plan did not dispatch exactly one candidate");
        if(mode==L"reject"){need(good.state!=ProfileHealthState::reachable&&good.stages.target_http.state!=ProfileStageState::confirmed,"Untrusted source pair accepted or invented target HTTP");return 0;}
        need(good.state==ProfileHealthState::reachable&&good.http_code==204,"First source target not confirmed");
        auto fallback=scan_source_profile_fixture(exe,profile,url("/pair-503"),url("/pair-204"));
        need(fallback.state==ProfileHealthState::reachable&&fallback.http_code==204,"Second source target not confirmed");
        auto failed=scan_source_profile_fixture(exe,profile,url("/pair-429"),url("/pair-503"));
        need(failed.state!=ProfileHealthState::reachable&&failed.http_code==429,"Both failed or rate limit lost");
        std::stop_source cancelled;cancelled.request_stop();
        need(scan_source_profile_fixture(exe,profile,url("/pair-204"),url("/pair-204"),cancelled.get_token()).state==ProfileHealthState::cancelled,"Pair cancellation not observed");
        auto after=probe_scan_controls_fixture(direct_control_url,direct_control_url);need(scanner_control_ok(after),"Independent owned control after scanner rating");need(scanner_rating_commit_allowed(measured_scope,scanner_observed_network(),before,after,true,true,false),"Production comparable commit guard rejected actual controlled network");need(!scanner_rating_commit_allowed(measured_scope,scanner_scope_digest("mismatched-network"),before,after,true,true,false)&&!scanner_rating_commit_allowed(measured_scope,scanner_observed_network(),before,after,true,true,true)&&!scanner_rating_commit_allowed(measured_scope,scanner_observed_network(),before,after,true,false,false),"Changed network/cancel cannot commit measured rating");
        struct RatingTemp{std::filesystem::path dir=std::filesystem::temp_directory_path()/("contour-rating-owned-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));~RatingTemp(){std::error_code ec;std::filesystem::remove_all(dir,ec);}} rating_temp;
        const auto logical=profile_id(profile);auto sample=scanner_rating_observation(good,true);need(sample.has_value(),"Actual successful HTTPS rating missing");{Store rating_store(rating_temp.dir);auto receipt=save_scanner_ratings(rating_store,measured_scope,{{logical,*sample,"2026-12-29T00:00:00Z"}});need(receipt.saved==1&&!receipt.failed,"Actual controlled sample not persisted");}{Store reopened(rating_temp.dir,true);auto observed=load_scanner_ratings(reopened,measured_scope,{logical});need(observed.size()==1&&observed.at(logical).checks==1&&observed.at(logical).successes==1&&observed.at(logical).median_ms==good.latency_ms,"Actual controlled source rating reopen mismatch");}
        need(scanner_rating_observation(good,true).has_value()&&scanner_rating_observation(fallback,true).has_value(),"Actual authenticated HTTPS samples not rated");need(!scanner_rating_observation(failed,true)&&!scanner_rating_observation(good,false),"Rate limit or plaintext incorrectly rated");
        ProfileHealth local_error;local_error.stages.local_gateway=true;local_error.stages.peer_tcp.state=ProfileStageState::failed;need(!scanner_rating_observation(local_error,true),"Local core error rated as inaccessible server");need(scanner_rating_observation(local_error,true,true)==-1,"Actual typed remote refusal rating");
        const IncrementalDigest digest=[](const std::string& value){return scanner_scope_digest(value);};
        IncrementalRunBasis basis;basis.registry=digest("owned registry");basis.network=measured_scope.network;basis.criteria=digest("owned exact full criteria");basis.start_utc=started_utc;basis.start_monotonic=started_mono;
        const auto definition=incremental_source_definition(basis.registry,"owned","https://owned.example/list","http",digest);
        auto inventory=IncrementalSourceInventory::build(definition,{}, {logical},true,false,digest);need(bool(inventory),"Owned exact source proof");
        need(build_incremental_candidates(basis,{{"owned",definition}},{{"owned",*inventory}},{{logical,{"owned"},{}}},digest)&&basis.complete,"Owned exact source plan basis");
        auto fresh=incremental_actual_observation(basis,0,good,false,incremental_now_utc());
        need(fresh.receipt&&fresh.receipt->measured==IncrementalMeasured::working&&fresh.receipt->profile==logical,"Actual controlled successful source receipt missing");
        auto ambiguous=incremental_actual_observation(basis,0,failed,false,incremental_now_utc());need(!ambiguous.receipt,"Rate limit/local ambiguous sample received freshness");
        const auto now=incremental_now_utc();
        need(incremental_receipts_publishable(basis,{0},{fresh},measured_scope,scanner_observed_network(),before,after,true,true,false,now),"Actual complete independently controlled receipt gate rejected");
        need(!incremental_receipts_publishable(basis,{0},{fresh},measured_scope,digest("other network"),before,after,true,true,false,now)&&
            !incremental_receipts_publishable(basis,{0},{fresh},measured_scope,basis.network,before,after,true,true,true,now)&&
            !incremental_receipts_publishable(basis,{0},{fresh},measured_scope,basis.network,before,after,true,false,false,now),"Changed scope/stop/incomplete receipt accepted");
        basis.candidates[0].receipt=fresh.receipt;
        if(profile.protocol!="direct"){SourceCache cache{"2026-12-30T00:00:00Z",{{utf8(argv[3]),"Owned measured","owned"}}};cache.rows[0].source_ids={"owned"};cache.rows[0].scan_receipt=fresh.receipt;
            auto& state=cache.source_states["owned"];state={{"complete",true},{"count",1}};need(bool(source_state_record_membership(state,definition,{logical},true,false,digest)),"Owned cache proof");
            {Store w(rating_temp.dir,false,false);save_source_cache(w,cache);}
            {Store r(rating_temp.dir,true);auto reopened=load_source_cache(r);need(reopened.rows[0].scan_receipt==fresh.receipt&&source_cache_reopen_membership(reopened,"owned",definition,digest),"Actual measured receipt/provenance reopen");basis.candidates[0].receipt=reopened.rows[0].scan_receipt;}}
        auto plan=build_incremental_plan(basis,incremental_now_utc(),std::chrono::steady_clock::now());need(plan.valid&&plan.fresh_working==1&&plan.indexes.empty(),"Fresh actual receipt not skipped");
        std::atomic_int zero_probes=0;auto zero=dispatch_source_lanes(plan.indexes,{},1,1,{}, {},[&](std::size_t,bool){++zero_probes;});need(zero.completed==0&&zero_probes==0,"Zero-work plan probed a candidate");
        basis.criteria=digest("changed exact criteria");plan=build_incremental_plan(basis,incremental_now_utc(),std::chrono::steady_clock::now());need(plan.valid&&plan.untested==1&&plan.indexes==std::vector<std::size_t>{0},"Changed criteria reused actual previous receipt");
        std::cout<<"PASS actual owned dispatched HTTPS source, exact controlled receipt, DPAPI reopen (classic), zero-work no probes, changed criteria untested\n";
        auto scope=ScannerRatingScope{scanner_scope_digest("owned-current-network"),scanner_saved_criteria(url("/pair-204"),204)},other=scope;other.criteria=scanner_saved_criteria(url("/pair-503"),204);need(scope.valid()&&scope!=other,"Exact URL and status rating criteria");
        std::cout<<"PASS real ordered HTTPS source pair, independent controls and measured rating evidence\n";return 0;
    }
    if(argc==7&&std::wstring(argv[1])==L"--source-incremental-cancel"){
        const auto exe=std::filesystem::absolute(argv[2]);const auto uri=utf8(argv[3]);const auto profile=GatewayProfile::parse(uri);const auto base=utf8(argv[4]);
        const auto seen=std::filesystem::path(argv[5]),release=std::filesystem::path(argv[6]);auto target=[&](const std::string& suffix){return Url::parse(base+suffix);};
        const auto control=Url::parse("https://127.0.0.1:"+std::to_string(target("/pair-204").port)+"/control-204");
        const auto before=probe_scan_controls_fixture(control,control);need(scanner_control_ok(before),"Owned cancellation controls before");
        const IncrementalDigest digest=[](const std::string& value){return scanner_scope_digest(value);};const auto id=profile_id(profile);
        IncrementalRunBasis basis;basis.registry=digest("owned cancel registry");basis.network=scanner_observed_network();basis.criteria=digest("owned cancel criteria");basis.start_utc=incremental_now_utc();basis.start_monotonic=std::chrono::steady_clock::now();
        const auto definition=incremental_source_definition(basis.registry,"owned","https://owned.example/list","http",digest);
        auto inventory=IncrementalSourceInventory::build(definition,{}, {id},true,false,digest);need(bool(inventory)&&build_incremental_candidates(basis,{{"owned",definition}},{{"owned",*inventory}},{{id,{"owned"},{}}},digest),"Owned cancellation basis");
        struct Temp{std::filesystem::path dir=std::filesystem::temp_directory_path()/("contour-source-cancel-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));~Temp(){std::error_code e;std::filesystem::remove_all(dir,e);}} temp;
        Store store(temp.dir);SourceCache original{"2026-12-30T00:00:00Z",{{uri,"Owned original","owned"}}};original.rows[0].source_ids={"owned"};
        auto& meta=original.source_states["owned"];meta={{"complete",true},{"count",1}};need(bool(source_state_record_membership(meta,definition,{id},true,false,digest)),"Owned previous proof");save_source_cache(store,original);
        auto manifest=store.setting_value("source-cache-manifest-v1");need(bool(manifest),"Owned previous manifest");
        const auto slot=Json::parse(*manifest).at("slot").get<std::string>();auto old_chunk=store.setting_value("source-cache-dpapi-v1-"+slot+"-0"),old_meta=store.setting_value("source-cache-meta-dpapi-v2-"+slot);
        std::stop_source stop;ProfileHealth result;SourceDispatchStats stats;std::exception_ptr failure;
        std::jthread worker([&]{try{stats=dispatch_source_lanes({0},{},1,1,{}, {},[&](std::size_t,bool){result=scan_source_profile_fixture(exe,profile,target("/incremental-gated"),target("/pair-204"),stop.get_token());},stop.get_token());}catch(...){failure=std::current_exception();}});
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);while(!std::filesystem::exists(seen)&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const bool observed=std::filesystem::exists(seen);stop.request_stop();{std::ofstream f(release);f<<"stop";}worker.join();need(observed&&!failure&&stop.stop_requested()&&stats.cancelled&&result.state==ProfileHealthState::cancelled,"Actual gated request cancellation not confirmed");
        auto outcome=incremental_actual_observation(basis,0,result,false,incremental_now_utc());need(!outcome.receipt,"Cancelled actual receipt published");
        ScannerRatingScope rating{basis.network,digest("owned rating")};need(!incremental_receipts_publishable(basis,{0},{outcome},rating,basis.network,before,{},true,false,true,incremental_now_utc()),"Cancelled commit authorized");
        need(store.setting_value("source-cache-manifest-v1")==manifest&&store.setting_value("source-cache-dpapi-v1-"+slot+"-0")==old_chunk&&store.setting_value("source-cache-meta-dpapi-v2-"+slot)==old_meta&&!load_source_cache(store).rows[0].scan_receipt,"Cancelled dispatch changed previous cache");
        std::cout<<"PASS actual owned gated in-flight source cancellation, zero receipt and exact previous DPAPI manifest/chunk/meta unchanged\n";return 0;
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
        need(before.detail[0].attempted&&before.detail[0].curl_code==0&&before.detail[0].tcp&&before.detail[0].tls&&before.detail[1].attempted&&!before.detail[2].attempted&&route_connectivity_detail(before).find("curl 0")!=std::string::npos,"Actual masked control stage receipt");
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
        if(good){if(measured.state!=ProfileHealthState::reachable)throw std::runtime_error(proxy.protocol+" native classic probe: "+measured.detail);need(!measured.stages.local_gateway&&measured.stages.peer_tcp.state==ProfileStageState::confirmed&&measured.stages.target_http.state==ProfileStageState::confirmed&&measured.stages.observed_http==200,"Actual classic peer/HTTP stage receipt missing");need(measured.stages.target_secure==endpoint.secure()&&measured.stages.target_tls.state==(endpoint.secure()?ProfileStageState::confirmed:ProfileStageState::not_applicable),"Classic target TLS scope incorrect");if(proxy.host=="127.0.0.1")need(measured.stages.proxy_dns.state==ProfileStageState::not_applicable,"Literal proxy invented DNS measurement");}
        else need(measured.state!=ProfileHealthState::reachable,"native classic negative accepted");
        std::stop_source stop;stop.request_stop();need(scan_profile({},proxy,endpoint,200,{},stop.get_token()).state==ProfileHealthState::cancelled,"classic cancellation");
        std::cout<<"PASS native classic "<<proxy.protocol<<(good?" success":" refusal")<<"\n";return 0;
    }
    need(argc==2||argc==4,"Xray path");auto exe=std::filesystem::absolute(argv[1]);
    if(argc==4){need(std::wstring(argv[2])==L"--https","HTTPS argument");auto endpoint=Url::parse(utf8(argv[3]));need(endpoint.secure(),"HTTPS target required");auto result=probe_profile(exe,GatewayProfile::parse("direct"),endpoint,200);
        if(result.state!=ProfileHealthState::reachable)throw std::runtime_error("HTTPS via verified peer failed: "+result.detail);need(result.stages.local_gateway&&result.stages.proxy_dns.state==ProfileStageState::unmeasured&&result.stages.target_secure&&result.stages.peer_tcp.state==ProfileStageState::confirmed&&result.stages.target_tls.state==ProfileStageState::confirmed&&result.stages.target_http.state==ProfileStageState::confirmed,"Strict HTTPS target stage receipt invalid");LoopbackFixture independent;auto control=probe_profile(exe,GatewayProfile::parse("direct"),Url::parse(independent.url("/200")),200,"status: ready.*");auto secure_summary=summarize_service_receipt({result},1,{control},1,false);need(independent.requests.load()==1&&secure_summary.passed&&secure_summary.complete&&secure_summary.local_tcp==1&&secure_summary.tls==1&&secure_summary.reachable==1&&secure_summary.http_codes=="200"&&secure_summary.control_ok==1,"Service summary lost strict HTTPS receipt");std::cout<<"PASS trusted HTTPS via actual owned proxy TCP peer\n";return 0;}
    LoopbackFixture target;
    auto direct=GatewayProfile::parse("direct");auto url=Url::parse(target.url("/200"));
    need(profile_scan_indices(3)==std::vector<std::size_t>({0,1,2})&&profile_scan_indices(3,1)==std::vector<std::size_t>({1}),"Saved profile selection dispatch differs");bool out_of_range=false;try{(void)profile_scan_indices(3,3);}catch(const std::out_of_range&){out_of_range=true;}need(out_of_range,"Stale selection would scan all");
    need(profile_scan_same_criteria(url.string(),200,url.string(),200)&&!profile_scan_same_criteria(url.string(),200,Url::parse(target.url("/403")).string(),200)&&!profile_scan_same_criteria(url.string(),200,url.string(),403)&&!profile_scan_same_criteria("",200,"",200),"Prior observation exact target/code isolation failed");
    const auto before_selected=target.requests.load();std::vector<GatewayProfile> owned_rows={GatewayProfile::parse("socks5://127.0.0.1:1"),direct,GatewayProfile::parse("socks5://127.0.0.1:2")};std::size_t selected_calls=0;for(const auto index:profile_scan_indices(owned_rows.size(),1)){++selected_calls;auto only=scan_profile(exe,owned_rows[index],url,200,"status: ready.*");need(only.state==ProfileHealthState::reachable&&only.stages.target_http.state==ProfileStageState::confirmed,"Selected owned profile did not produce real HTTP receipt");}need(selected_calls==1&&target.requests.load()==before_selected+1,"Selected dispatch probed more than one profile");
    std::cout<<"PASS exact selected profile dispatch, owned HTTP receipt, no other candidate probe\n";
    auto first=probe_profile(exe,direct,url,200,"status: ready.*");
    if(first.state!=ProfileHealthState::reachable)throw std::runtime_error("Direct fixture failed: "+first.detail);
    need(first.stages.local_gateway&&!first.stages.target_secure&&first.stages.proxy_dns.state==ProfileStageState::unmeasured&&first.stages.peer_tcp.state==ProfileStageState::confirmed&&first.stages.target_tls.state==ProfileStageState::not_applicable&&first.stages.target_http.state==ProfileStageState::confirmed&&first.stages.observed_http==200,"Local gateway receipt misattributes DNS/TCP/TLS/HTTP");
    auto bad_status=probe_profile(exe,direct,Url::parse(target.url("/403")),200);
    need(bad_status.state==ProfileHealthState::unexpected_http&&bad_status.http_code==403,"HTTP 403 accepted as reachable");need(bad_status.stages.target_http.state==ProfileStageState::confirmed&&bad_status.stages.observed_http==403&&bad_status.stages.expected_http==200&&profile_http_stage_label(bad_status.stages).find("403")!=std::string::npos,"Actual HTTP refusal not separately preserved");
    LoopbackFixture independent_control;auto actual_control=probe_profile(exe,direct,Url::parse(independent_control.url("/200")),200,"status: ready.*");auto failed_control=probe_profile(exe,direct,Url::parse(independent_control.url("/403")),200);auto receipt=summarize_service_receipt({first,bad_status},2,{actual_control},1,false);need(independent_control.requests.load()==2&&!receipt.passed&&receipt.complete&&receipt.local_tcp==2&&receipt.tls==0&&receipt.reachable==1&&receipt.control_ok==1&&receipt.http_codes=="200/403","Service summary hid actual refusal or fabricated TLS");auto failed_summary=summarize_service_receipt({first},1,{failed_control},1,false);need(failed_summary.complete&&!failed_summary.passed&&failed_summary.reachable==1&&failed_summary.control_ok==0,"Independent control failure falsely passed");auto incomplete=summarize_service_receipt({first},2,{},1,true);need(!incomplete.passed&&!incomplete.complete&&incomplete.reachable==1&&incomplete.control_ok==0,"Incomplete/cancelled service result accepted");
    need(service_receipt_current(true,"network-a","network-a",4,4)&&!service_receipt_current(false,"network-a","network-a",4,4)&&!service_receipt_current(true,"network-a","network-b",4,4)&&!service_receipt_current(true,"network-a","network-a",4,5)&&!service_receipt_current(true,"","",4,4),"Service receipt survived stale listener/network/route");
    NativeGateway upstream;upstream.start(exe,direct);
    for(int n=0;n<100&&upstream.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
    need(upstream.poll()==GatewayPhase::listening,"Owned upstream not running");
    auto bound=upstream.probe_binding();need(bound&&bound->valid(),"Existing listener binding unavailable");auto before_bound=target.requests.load();
    auto active=probe_gateway_binding(*bound,url,200,"status: ready.*");need(active.state==ProfileHealthState::reachable&&target.requests.load()==before_bound+1&&bound->port()==upstream.port(),"Actual existing gateway probe failed");
    auto profile=GatewayProfile::parse("socks5://"+upstream.user()+":"+upstream.password()+"@127.0.0.1:"+std::to_string(upstream.port()));
    auto proxied=probe_profile(exe,profile,url,200,"status: ready.*");
    if(proxied.state!=ProfileHealthState::reachable)throw std::runtime_error("Two-hop fixture failed: "+proxied.detail);
    upstream.stop();auto before=target.requests.load();need(!bound->valid(),"Stopped owner still accepted");need(probe_gateway_binding(*bound,url,200).state!=ProfileHealthState::reachable&&target.requests.load()==before,"Stale binding bypassed stopped proxy");auto down=probe_profile(exe,profile,url,200,"status: ready.*");
    need(down.state!=ProfileHealthState::reachable,"Offline upstream bypassed");need(down.stages.target_http.state!=ProfileStageState::confirmed,"Failed upstream invented target HTTP response");
    need(target.requests.load()==before,"HTTP request reached fixture without the selected upstream");
    std::stop_source cancelled;cancelled.request_stop();need(probe_profile(exe,direct,url,200,{},cancelled.get_token()).state==ProfileHealthState::cancelled,"Cancel failed");
    std::cout<<"PASS native profile health check, exact HTTP status, owned upstream and no direct fallback, cancellation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
