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
        request["command"]="unexpected";
        if(validate_route_host_fixture(helper,request,detail))throw std::runtime_error("Unknown field passed elevated host");
        std::cout<<"PASS same-user PID-bound private named pipe and strict route plan; validation fixture made no network changes\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL route host: "<<e.what()<<"\n";return 1;}
}
