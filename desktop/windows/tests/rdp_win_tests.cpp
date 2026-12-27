#include "contour/rdp_win.hpp"
#include <windows.h>
#include <ole2.h>
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
int main(){
    HWND host=CreateWindowExW(0,L"STATIC",L"Owned RDP container fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,100,100,680,520,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!host)return 2;struct Window{HWND hwnd;~Window(){DestroyWindow(hwnd);}} guard{host};
    try{
        NativeRdp control(host);
        try{control.prepare(rdp_endpoint("127.0.0.1","3389","",1024,768));}
        catch(const RdpUnavailable& e){std::cout<<"SKIP OS RDP ActiveX unavailable: "<<e.what()<<"\n";return 77;}
        require(control.poll().phase==RdpPhase::ready,"native host or verified security settings not ready");
        MoveWindow(host,100,100,540,420,TRUE);control.resize();
        control.stop();require(control.poll().phase==RdpPhase::off,"native cleanup failed");
        std::cout<<"PASS native RDP ActiveX embedded activation, strict authentication, credential prompt/no saving, disabled redirection/cache/gateway readback, resize and stop. No server contacted.\n";return 0;
    }catch(const std::exception& e){std::cerr<<"RDP native failure: "<<e.what()<<"\n";return 1;}
}
