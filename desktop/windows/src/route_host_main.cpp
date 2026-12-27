#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <fstream>
#include <chrono>
#include <iostream>
#include <map>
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
int wmain(int argc,wchar_t** argv){
    try{
        bool validate=false;
#ifdef CONTOUR_ROUTE_VALIDATION_TEST
        validate=argc==6&&std::wstring(argv[5])==L"--validate";if(!validate)throw std::runtime_error("Fixture mode required");
#endif
        if((!validate&&argc!=5)||(validate&&argc!=6)||std::wstring(argv[1])!=L"--pipe"||std::wstring(argv[3])!=L"--parent")throw std::runtime_error("Explicit local peer required");
        std::size_t consumed=0;std::wstring number=argv[4];auto parent=std::stoul(number,&consumed);
        if(!parent||parent>MAXDWORD||consumed!=number.size())throw std::runtime_error("Invalid parent");
        auto root=routepipe::self_path().parent_path();
        auto required=root/(validate?L"contour-route-host-tests.exe":L"Contour.exe");
        if(!routepipe::same_path(routepipe::process_path(static_cast<DWORD>(parent)),required))throw std::runtime_error("Unexpected pipe server executable");
        routepipe::Handle pipe(routepipe::client(argv[2],static_cast<DWORD>(parent)));
        Json envelope;if(routepipe::receive_json(pipe.h,envelope,20000)!=routepipe::Io::ok)throw std::runtime_error("Plan delivery failed");
        TunnelOptions plan;std::map<std::string,std::pair<unsigned short,std::string>> local;
        try{
            if(!envelope.is_object()||envelope.size()!=2||envelope.value("op","")!="start"||!envelope.contains("plan"))throw std::runtime_error("Invalid request");
            GUID g{};wchar_t wide_guid[40]{};if(FAILED(CoCreateGuid(&g))||!StringFromGUID2(g,wide_guid,40))throw std::runtime_error("Tunnel identity");
            std::string guid=utf8(std::wstring(wide_guid).substr(1,36));
            auto verify_process=[](const std::string& path){return canonical_executable(std::filesystem::path(wide(path)));};
            auto module=[&](const std::string& kind,unsigned short port){auto path=verified_module(root,static_cast<DWORD>(parent),kind,port);local[kind]={port,path};return path;};
            plan=parse_tunnel_request(envelope.at("plan"),registry(root),"Contour-"+guid.substr(0,8),guid,verify_process,module);
        }catch(...){routepipe::wipe(envelope);routepipe::send_json(pipe.h,{{"state","error"},{"detail","Tunnel plan rejected by elevated host"},{"rollback_confirmed",true}});return 1;}
        routepipe::wipe(envelope);
#ifdef CONTOUR_ROUTE_VALIDATION_TEST
        if(validate){routepipe::send_json(pipe.h,{{"state","validated"}});return 0;}
#endif
        if(routepipe::send_json(pipe.h,{{"state","preparing"}})!=routepipe::Io::ok)return 1;
        NativeTunnelRun run;run.start(root/L"Modules"/L"xray"/L"xray.exe",plan);
        const auto reply=[&](){auto state=run.poll();auto detail=run.error();bool restored=false;if(state==TunnelRunPhase::error)restored=run.stop();Json status={{"state",state_name(state)},{"detail",detail},{"rollback_confirmed",restored}};if(state==TunnelRunPhase::ready){status["interface_guid"]=plan.guid;try{status["card_pools"]=encode_card_pool_telemetry(run.card_pool_telemetry());}catch(...){status["card_pools"]=Json::array();}}return routepipe::send_json(pipe.h,status);};
        if(reply()!=routepipe::Io::ok)return 1;
        if(run.poll()==TunnelRunPhase::error)return 1;
        auto heartbeat=std::chrono::steady_clock::now(),last_check=heartbeat;
        for(;;){
            Json cmd;auto status=routepipe::receive_json(pipe.h,cmd,250);
            if(status==routepipe::Io::closed||status==routepipe::Io::error)break;
            auto now=std::chrono::steady_clock::now();
            if(status==routepipe::Io::ok){
                if(!cmd.is_object()||cmd.size()!=1||!cmd.contains("op")||!cmd["op"].is_string())break;
                auto op=cmd["op"].get<std::string>();
                if(op=="stop"){
                    bool clean=run.stop();routepipe::send_json(pipe.h,{{"state",clean?"stopped":"error"},{"detail",run.error()},{"rollback_confirmed",clean}});return clean?0:1;
                }
                if(op!="ping")break;heartbeat=now;
                if(now-last_check>=std::chrono::seconds(1)){
                    try{for(const auto& [kind,binding]:local)if(verified_module(root,static_cast<DWORD>(parent),kind,binding.first)!=binding.second)throw std::runtime_error("Local gateway changed");}
                    catch(...){bool clean=run.stop();routepipe::send_json(pipe.h,{{"state","error"},{"detail",clean?"Owned local gateway disconnected; system tunnel stopped":"Owned local gateway disconnected; rollback not confirmed"},{"rollback_confirmed",clean}});return 1;}
                    last_check=now;
                }
                if(reply()!=routepipe::Io::ok)return 1;
                if(run.poll()==TunnelRunPhase::error)return 1;
            }
            if(now-heartbeat>std::chrono::seconds(8))break;
        }
        return run.stop()?0:1;
    }catch(...){std::cerr<<"Route host initialization failed"<<std::endl;return 1;}
}
