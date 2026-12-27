#include <windows.h>
#include "contour/tunnel_run_win.hpp"
#include "contour/route_monitor_win.hpp"
#include "contour/platform.hpp"
#include <chrono>
#include <iostream>
#include <thread>
using namespace contour;
int wmain(int argc,wchar_t** argv){
    try{
        wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true")throw std::runtime_error("Disposable CI fixture only");
        if(argc!=9)throw std::runtime_error("Expected core, name, GUID, IPv6 gateway, IPv6 host, client path, TCP and UDP ports");
        auto port=[](const wchar_t* v){std::size_t n=0;std::wstring text(v);auto value=std::stoul(text,&n);if(n!=text.size()||!value||value>65535)throw std::runtime_error("Invalid fixture port");return static_cast<unsigned short>(value);};
        TunnelFixture fixture{utf8(argv[2]),utf8(argv[3]),utf8(argv[4]),utf8(argv[5]),utf8(argv[6]),port(argv[7]),port(argv[8])};
        NativeTunnelRun run;run.start_fixture(std::filesystem::absolute(argv[1]),fixture);
        for(int n=0;n<400&&run.poll()==TunnelRunPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if(run.poll()!=TunnelRunPhase::ready)throw std::runtime_error(run.error().empty()?"Native TUN not ready":run.error());
        NativeRouteMonitor meter;meter.select(fixture.guid);for(int i=0;i<50&&!meter.snapshot().available;++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if(!meter.snapshot().available||!read_route_adapter(fixture.guid))throw std::runtime_error("Exact native TUN adapter counters unavailable");
        std::cout<<"READY"<<std::endl;
        std::string command;bool expected=static_cast<bool>(std::getline(std::cin,command))&&command=="STOP";
        bool traffic=false;for(int i=0;i<35;++i){auto s=meter.snapshot();if(s.total_rx>0&&s.total_tx>0){traffic=true;break;}std::this_thread::sleep_for(std::chrono::milliseconds(100));}
        auto measured=meter.snapshot();meter.select({});auto stopped=meter.snapshot();if(!run.stop())throw std::runtime_error(run.error());
        if(!traffic||stopped.active||stopped.total_rx<measured.total_rx||stopped.total_tx<measured.total_tx||read_route_adapter(fixture.guid))throw std::runtime_error("Native counter deltas / stop condition not proven");
        std::cerr<<"PASS measured exact TUN adapter counters: received "<<measured.total_rx<<" sent "<<measured.total_tx<<std::endl;
        if(!expected)throw std::runtime_error("Supervisor parent disconnected");
        std::cout<<"STOPPED"<<std::endl;return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL native TUN supervisor: "<<e.what()<<std::endl;return 1;}
}
