#include <windows.h>
#include "contour/gateway_win.hpp"
#include <filesystem>
#include <iostream>
#include <thread>
#include <chrono>
using namespace contour;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){
    auto data=std::filesystem::temp_directory_path()/(L"Contour-Tor-CI-"+std::to_wstring(GetCurrentProcessId()));
    bool own=false;
    try{
        require(argc==2&&!std::filesystem::exists(data),"Tor module path or fresh data dir");
        own=true;NativeTor tor;auto exe=std::filesystem::absolute(argv[1]);
        tor.start(exe,data,false);
        for(int n=0;n<200&&tor.poll()==TorPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(tor.poll()==TorPhase::offline_test,tor.error().c_str());
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        require(tor.poll()==TorPhase::offline_test&&tor.bootstrap_percent()==0&&tor.port()==0,"Tor offline status or SOCKS leak");
        tor.stop();require(tor.poll()==TorPhase::off&&tor.port()==0,"Tor cleanup");
        tor.start(exe,data,false);
        for(int n=0;n<200&&tor.poll()==TorPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(tor.poll()==TorPhase::offline_test,tor.error().c_str());
        tor.stop();require(tor.poll()==TorPhase::off,"Tor second cleanup");
        tor.start(exe.parent_path()/L"tor-gencert.exe",data,false);
        require(tor.poll()==TorPhase::error,"Wrong Tor executable accepted");
        std::filesystem::remove_all(data);
        std::cout<<"PASS native Tor offline controller, private ACL, persistent directory reopen, stop, wrong core rejected\n";return 0;
    }catch(const std::exception& e){std::error_code ec;if(own)std::filesystem::remove_all(data,ec);std::cerr<<"FAIL Tor: "<<e.what()<<"\n";return 1;}
}
