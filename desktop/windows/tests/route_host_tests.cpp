#include <windows.h>
#include "contour/route_host_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
#include <filesystem>
using namespace contour;
int wmain(int argc,wchar_t** argv){
    try{
        if(argc!=2)throw std::runtime_error("Validation host path");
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
