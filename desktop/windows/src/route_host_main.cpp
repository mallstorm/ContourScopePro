#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <fstream>
#include <chrono>
#include <iostream>
#include <map>
#include <mutex>
#include <atomic>
#include <thread>
#include "contour/tunnel_run_win.hpp"
#include "contour/tunnel_request.hpp"
#include "contour/dns_health.hpp"
#include "contour/process_routes_win.hpp"
#include "route_pipe_win.hpp"
#include "native_integrity_win.hpp"
#include "contour_i2p_manifest.hpp"
using namespace contour;
namespace {
DWORD owner_of(unsigned short port){
    DWORD size=0;GetExtendedTcpTable(nullptr,&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!size||size>8*1024*1024)throw std::runtime_error("Local module listener unavailable");
    std::vector<unsigned char> bytes(size);
    if(GetExtendedTcpTable(bytes.data(),&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)throw std::runtime_error("Local module listener unavailable");
    auto table=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(bytes.data());DWORD owner=0;
    for(DWORD j=0;j<table->dwNumEntries;++j){const auto& r=table->table[j];if(r.dwLocalAddr==htonl(INADDR_LOOPBACK)&&ntohs(static_cast<unsigned short>(r.dwLocalPort))==port){if(owner&&owner!=r.dwOwningPid)throw std::runtime_error("Conflicting listener owner");owner=r.dwOwningPid;}}
    if(!owner)throw std::runtime_error("Local module not listening");return owner;
}
bool parent_is(DWORD child,DWORD parent){
    routepipe::Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(snapshot.h==INVALID_HANDLE_VALUE)return false;
    PROCESSENTRY32W r{};r.dwSize=sizeof(r);
    if(Process32FirstW(snapshot.h,&r))do{if(r.th32ProcessID==child)return r.th32ParentProcessID==parent;}while(Process32NextW(snapshot.h,&r));return false;
}
std::string verified_module(const std::filesystem::path& root,DWORD parent,const std::string& kind,unsigned short port){
    std::filesystem::path exe;std::string sha;
    if(kind=="dpi"){exe=root/L"Modules"/L"dpi"/L"ciadpi.exe";sha="eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4";}
    else if(kind=="tor"){exe=root/L"Modules"/L"tor"/L"tor"/L"tor.exe";sha="67a4e82af0ff88e04d0cda06d185ce9f140001f182d485295f6e0442925abf43";}
    else if(kind=="i2p"){exe=root/L"Modules"/L"i2p"/L"i2pd.exe";sha=i2p_binary_sha;if(sha.empty())throw std::runtime_error("I2P module is not bundled");}
    else throw std::runtime_error("Unsupported local gateway type");
    auto owner=owner_of(port);
    if(!parent_is(owner,parent)||!routepipe::same_user(owner))throw std::runtime_error("Local gateway is not owned by this Contour process");
    auto expected=canonical_executable(exe),actual=canonical_executable(routepipe::process_path(owner));
    if(!routepipe::same_path(std::filesystem::path(wide(expected)),std::filesystem::path(wide(actual))))throw std::runtime_error("Local gateway executable mismatch");
    routepipe::Handle file(CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    if(file.h==INVALID_HANDLE_VALUE||!verify_native_file(file.h,sha)||owner_of(port)!=owner)throw std::runtime_error("Local gateway integrity or owner mismatch");
    return expected;
}
Json registry(const std::filesystem::path& root){
    auto file=root/L"Modules"/L"dns-registry.json";auto size=std::filesystem::file_size(file);
    if(!size||size>128*1024)throw std::runtime_error("DNS registry size");
    std::ifstream input(file,std::ios::binary);std::string bytes(static_cast<std::size_t>(size),0);
    if(!input.read(bytes.data(),static_cast<std::streamsize>(bytes.size())))throw std::runtime_error("DNS registry unavailable");
    auto j=Json::parse(bytes);validate_dns_registry(j);return j;
}
std::string state_name(TunnelRunPhase p){
    switch(p){case TunnelRunPhase::off:return "off";case TunnelRunPhase::starting:return "starting";case TunnelRunPhase::ready:return "ready";case TunnelRunPhase::error:return "error";}return "error";
}
}
// The pipe stays responsive while the one supervisor worker owns NativeTunnelRun.
// Status records contain only bounded stage names, exit codes, HTTP statuses and rollback booleans.
std::string safe_route_detail(std::string detail){
    if(detail.size()>1024||detail.find("://")!=std::string::npos||detail.find('\\')!=std::string::npos||detail.find('@')!=std::string::npos||std::any_of(detail.begin(),detail.end(),[](unsigned char c){return c<32;}))return "Tunnel operation failed; sensitive detail omitted";
    return detail;
}
struct SupervisorState {
    std::mutex mutex;Json value={{"state","preparing"},{"stage","preflight"},{"detail",""}};bool done=false;
    void publish(Json next,bool final=false){std::lock_guard lock(mutex);value=std::move(next);done=final;}
    void stage(const std::string& stage){std::lock_guard lock(mutex);if(done)return;value["stage"]=stage;if(stage=="rollback")value["state"]="stopping";}
    std::pair<Json,bool> snapshot(){std::lock_guard lock(mutex);return {value,done};}
};
int service_supervisor_pipe(HANDLE pipe,SupervisorState& state,std::jthread& worker){
    auto heartbeat=std::chrono::steady_clock::now(),last_status=heartbeat-std::chrono::seconds(2);bool stopping=false,connected=true;
    while(connected){
        auto [snapshot,done]=state.snapshot();const auto now=std::chrono::steady_clock::now();
        if(done){const bool ok=routepipe::send_json(pipe,snapshot)==routepipe::Io::ok;worker.join();if(ok){const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(4);while(std::chrono::steady_clock::now()<until){Json ack;auto received=routepipe::receive_json(pipe,ack,250);if(received==routepipe::Io::closed||received==routepipe::Io::error)break;if(received==routepipe::Io::ok&&ack.is_object()&&ack.size()==1&&ack.value("op","")=="final-ack")break;}}return ok&&snapshot.value("state","")=="stopped"?0:1;}
        if(now-last_status>=std::chrono::seconds(1)){if(stopping){snapshot["state"]="stopping";snapshot["stage"]="stop-requested";}if(routepipe::send_json(pipe,snapshot,2000)!=routepipe::Io::ok){connected=false;break;}last_status=now;}
        Json cmd;auto status=routepipe::receive_json(pipe,cmd,200);
        if(status==routepipe::Io::closed||status==routepipe::Io::error){connected=false;break;}
        if(status==routepipe::Io::ok){if(!cmd.is_object()||cmd.size()!=1||!cmd.contains("op")||!cmd["op"].is_string()){connected=false;break;}auto op=cmd["op"].get<std::string>();if(op=="stop"){stopping=true;worker.request_stop();heartbeat=now;}else if(op=="ping")heartbeat=now;else{connected=false;break;}}
        if(!stopping&&now-heartbeat>std::chrono::seconds(8)){connected=false;break;}
    }
    worker.request_stop();worker.join();auto [final,done]=state.snapshot();return done&&final.value("rollback_confirmed",false)?0:1;
}
int wmain(int argc,wchar_t** argv){
    routepipe::Handle pipe;bool mutation_authorized=false;
    try{
        bool validate=false,recover=false,protocol_fixture=false,protocol_error=false;
#ifdef CONTOUR_ROUTE_VALIDATION_TEST
        validate=argc==6&&std::wstring(argv[5])==L"--validate";protocol_error=argc==6&&std::wstring(argv[5])==L"--protocol-error-fixture";protocol_fixture=protocol_error||(argc==6&&std::wstring(argv[5])==L"--protocol-fixture");if(!validate&&!protocol_fixture)throw std::runtime_error("Fixture mode required");if(protocol_fixture){wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true")throw std::runtime_error("Disposable CI protocol fixture only");}
#else
        recover=argc==6&&std::wstring(argv[5])==L"--recover";
#endif
        if((!validate&&!recover&&!protocol_fixture&&argc!=5)||((validate||recover||protocol_fixture)&&argc!=6)||std::wstring(argv[1])!=L"--pipe"||std::wstring(argv[3])!=L"--parent")throw std::runtime_error("Explicit local peer required");
        std::size_t consumed=0;std::wstring number=argv[4];auto parent=std::stoul(number,&consumed);
        if(!parent||parent>MAXDWORD||consumed!=number.size())throw std::runtime_error("Invalid parent");
        auto root=routepipe::self_path().parent_path();
        auto required=root/((validate||protocol_fixture)?L"contour-route-host-tests.exe":L"Contour.exe");
        if(!routepipe::same_path(routepipe::process_path(static_cast<DWORD>(parent)),required))throw std::runtime_error("Unexpected pipe server executable");
        pipe.h=routepipe::client(argv[2],static_cast<DWORD>(parent));
        Json envelope;if(routepipe::receive_json(pipe.h,envelope,20000)!=routepipe::Io::ok)throw std::runtime_error("Plan delivery failed");
        if(recover){
            if(!envelope.is_object()||envelope.size()!=2||envelope.value("op","")!="recover"||!envelope.contains("receipt"))throw std::runtime_error("Invalid read-only recovery request");
            auto assessment=assess_route_recovery(envelope.at("receipt"),true);routepipe::wipe(envelope);routepipe::send_json(pipe.h,{{"state","recovery"},{"stage","read-only-baseline-verification"},{"assessment",assessment}});return 0;
        }
        TunnelOptions plan;std::map<std::string,std::pair<unsigned short,std::string>> local;
        try{
            if(!envelope.is_object()||envelope.size()!=2||envelope.value("op","")!="start"||!envelope.contains("plan"))throw std::runtime_error("Invalid request");
            GUID g{};wchar_t wide_guid[40]{};if(FAILED(CoCreateGuid(&g))||!StringFromGUID2(g,wide_guid,40))throw std::runtime_error("Tunnel identity");
            std::string guid=utf8(std::wstring(wide_guid).substr(1,36));
            auto verify_process=[](const std::string& path){return canonical_executable(std::filesystem::path(wide(path)));};
            auto module=[&](const std::string& kind,unsigned short port){auto path=verified_module(root,static_cast<DWORD>(parent),kind,port);local[kind]={port,path};return path;};
            plan=parse_tunnel_request(envelope.at("plan"),registry(root),"Contour-"+guid.substr(0,8),guid,verify_process,module);
        }catch(...){routepipe::wipe(envelope);routepipe::send_json(pipe.h,{{"state","error"},{"stage","plan-validation"},{"detail","Tunnel plan rejected by elevated host"},{"rollback_confirmed",true},{"rollback",{{"restored",true},{"no_mutation",true}}}});return 1;}
        routepipe::wipe(envelope);
#ifdef CONTOUR_ROUTE_VALIDATION_TEST
        if(validate){routepipe::send_json(pipe.h,{{"state","validated"}});return 0;}
#endif
        // The durable acknowledgement must precede any system route mutation.
        auto baseline=capture_route_recovery_baseline(plan.guid);
        if(routepipe::send_json(pipe.h,{{"state","baseline"},{"stage","baseline-captured"},{"receipt",baseline}})!=routepipe::Io::ok)return 1;
        bool acknowledged=false;const auto ack_until=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        while(std::chrono::steady_clock::now()<ack_until){Json command;auto code=routepipe::receive_json(pipe.h,command,300);if(code==routepipe::Io::closed||code==routepipe::Io::error)return 1;if(code!=routepipe::Io::ok)continue;if(command.is_object()&&command.size()==2&&command.value("op","")=="baseline-ack"&&command.value("guid","")==plan.guid){acknowledged=true;break;}if(command.is_object()&&command.size()==1&&command.value("op","")=="ping"){if(routepipe::send_json(pipe.h,{{"state","preparing"},{"stage","baseline-acknowledgement"}})!=routepipe::Io::ok)return 1;continue;}if(command.is_object()&&command.size()==1&&command.value("op","")=="stop"){routepipe::send_json(pipe.h,{{"state","stopped"},{"stage","cancelled-before-mutation"},{"rollback_confirmed",true},{"rollback",{{"restored",true},{"no_mutation",true}}}});return 0;}break;}
        if(!acknowledged){routepipe::send_json(pipe.h,{{"state","error"},{"stage","baseline-acknowledgement"},{"detail","Recovery receipt was not durably acknowledged; system routes unchanged"},{"rollback_confirmed",true},{"rollback",{{"restored",true},{"no_mutation",true}}}});return 1;}
        mutation_authorized=!protocol_fixture;
        SupervisorState state;
#ifdef CONTOUR_ROUTE_VALIDATION_TEST
        if(protocol_fixture){std::jthread worker([&](std::stop_token stop){state.publish({{"state","starting"},{"stage","protocol-fixture-delayed-worker"},{"detail",""}});const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2300);while(!stop.stop_requested()&&(!protocol_error||std::chrono::steady_clock::now()<deadline))std::this_thread::sleep_for(std::chrono::milliseconds(100));const bool fail=protocol_error&&!stop.stop_requested();state.publish({{"state",fail?"error":"stopped"},{"stage",fail?"protocol-fixture-terminal-error":"protocol-fixture-no-mutation"},{"detail",fail?"Owned protocol fixture terminal transition":""},{"rollback_confirmed",true},{"rollback",{{"restored",true},{"no_mutation",true}}}},true);});return service_supervisor_pipe(pipe.h,state,worker);}
#endif
        std::jthread worker([&](std::stop_token stop){
            NativeTunnelRun run;run.set_stage_observer([&](const std::string& stage){state.stage(stage);});
            auto finish=[&](const std::string& kind,const std::string& stage,const std::string& detail){auto original=detail;if(!run.rollback_confirmed()){state.stage("rollback");run.stop();original+=(original.empty()?"":"; ")+std::string(run.rollback_confirmed()?"second baseline verification confirmed restoration":"second baseline verification still incomplete");}state.publish({{"state",kind},{"stage",stage},{"detail",safe_route_detail(original)},{"rollback_confirmed",run.rollback_confirmed()},{"rollback",run.rollback_status()}},true);};
            try{
                run.start(root/L"Modules"/L"xray"/L"xray.exe",plan,baseline,stop);
                auto last_check=std::chrono::steady_clock::now()-std::chrono::seconds(2);
                for(;;){
                    auto phase=run.poll(stop);
                    if(phase==TunnelRunPhase::error){finish("error","supervisor-failure",run.error());return;}
                    if(stop.stop_requested()){const bool graceful=run.stop();finish(run.rollback_confirmed()?"stopped":"error","rollback",graceful?"":run.error());return;}
                    if(phase==TunnelRunPhase::off){finish("error","unexpected-supervisor-stop","Tunnel stopped before readiness");return;}
                    Json current={{"state",state_name(phase)},{"stage",phase==TunnelRunPhase::ready?"ready":"interface-route-dns-wfp-readiness"},{"detail",""}};
                    if(phase==TunnelRunPhase::ready){current["interface_guid"]=plan.guid;try{current["card_pools"]=encode_card_pool_telemetry(run.card_pool_telemetry());}catch(...){current["card_pools"]=Json::array();}try{current["route_traffic"]=encode_route_traffic(run.route_traffic());}catch(...){current["route_traffic"]=Json::array();}}
                    state.publish(std::move(current));
                    const auto now=std::chrono::steady_clock::now();if(now-last_check>=std::chrono::seconds(1)){
                        try{for(const auto& [kind,binding]:local)if(verified_module(root,static_cast<DWORD>(parent),kind,binding.first)!=binding.second)throw std::runtime_error("Local gateway changed");}
                        catch(...){run.stop();finish("error","owned-local-gateway",run.rollback_confirmed()?"Owned local gateway disconnected; restoration confirmed":"Owned local gateway disconnected; restoration not confirmed");return;}last_check=now;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }catch(...){run.stop();finish("error","supervisor-exception","Tunnel supervisor operation failed");}
        });
        return service_supervisor_pipe(pipe.h,state,worker);
    }catch(...){if(pipe.h)routepipe::send_json(pipe.h,{{"state","error"},{"stage","host-initialization"},{"detail","Route host initialization failed"},{"rollback_confirmed",!mutation_authorized},{"rollback",{{"restored",!mutation_authorized},{"no_mutation",!mutation_authorized}}}});std::cerr<<"Route host initialization failed"<<std::endl;return 1;}
}
