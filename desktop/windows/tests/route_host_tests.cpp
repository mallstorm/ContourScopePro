#include <windows.h>
#include "contour/route_host_win.hpp"
#include "contour/tunnel_run_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
#include <filesystem>
using namespace contour;
int wmain(int argc,wchar_t** argv){
    try{
        if(argc!=2)throw std::runtime_error("Validation host path");
        auto boot=route_restart_checkpoint();if(route_restart_observed(boot,boot))throw std::runtime_error("Same boot accepted as a restart");
        const std::uint64_t old_boot=100000000000ULL,old_uptime=1000000ULL,old_seen=old_boot+old_uptime*10000ULL,new_boot=old_seen+50000000ULL,new_uptime=30000ULL,new_seen=new_boot+new_uptime*10000ULL;
        Json before={{"uptime_ms",old_uptime},{"observed_100ns",old_seen},{"boot_estimate_100ns",old_boot}},after={{"uptime_ms",new_uptime},{"observed_100ns",new_seen},{"boot_estimate_100ns",new_boot}};
        if(!route_restart_observed(before,after))throw std::runtime_error("Coherent reboot evidence rejected");auto clock_only=after;clock_only["uptime_ms"]=old_uptime;clock_only["observed_100ns"]=new_boot+old_uptime*10000ULL;
        if(route_restart_observed(before,clock_only)||route_restart_observed(Json::object(),after))throw std::runtime_error("Clock-only or missing checkpoint accepted");
        const auto legacy=assess_route_recovery(Json::object(),false);if(legacy.value("confirmed",false)||legacy.value("legacy_current_clean",false))throw std::runtime_error("Legacy no-proof assessment incorrectly accepted");

        wchar_t self[32768]{};auto n=GetModuleFileNameW(nullptr,self,32768);
        if(!n||n>=32768)throw std::runtime_error("Parent path");
        Json request={{"schema",1},{"fallback","block"},{"dns","google"},{"dns_via_default",false},
            {"cards",Json::array({Json{{"mode","direct"},{"executables",Json::array({utf8(std::wstring(self,n))})},{"domains",Json::array()}}})}};
        auto helper=std::filesystem::absolute(argv[1]);std::string detail;
        if(!validate_route_host_fixture(helper,request,detail))throw std::runtime_error("Valid same-user pipe plan rejected: "+detail);
        wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)==4&&std::wstring(ci)==L"true"){for(int scenario=0;scenario<4;++scenario)if(!validate_route_recovery_protocol_fixture(helper,request,scenario,detail))throw std::runtime_error("Recovery protocol fixture "+std::to_string(scenario)+": "+detail);std::cout<<"PASS actual authenticated baseline acknowledgement, abrupt pipe loss before mutation, responsive delayed supervisor heartbeat, post-ack loss, terminal failure receipt and read-only restored baseline\n";}
        request["command"]="unexpected";
        if(validate_route_host_fixture(helper,request,detail))throw std::runtime_error("Unknown field passed elevated host");
        std::cout<<"PASS same-user PID-bound private named pipe and strict route plan; validation fixture made no network changes\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL route host: "<<e.what()<<"\n";return 1;}
}
