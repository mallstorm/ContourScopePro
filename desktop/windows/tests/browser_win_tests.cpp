#include <windows.h>
#include <objbase.h>
#include "contour/browser_win.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>
using namespace contour;
namespace {
void need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
template<class Predicate>bool until(Predicate predicate,int seconds){
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
    while(std::chrono::steady_clock::now()<end){
        MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
        if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }return false;
}
bool reached(NativeBrowser& b,const std::string& title){
    until([&]{auto s=b.snapshot();return s.phase==BrowserPhase::error||s.phase==BrowserPhase::unavailable||(s.phase==BrowserPhase::ready&&s.title==title&&s.http_code==200);},25);
    auto s=b.snapshot();return s.phase==BrowserPhase::ready&&s.title==title&&s.http_code==200;
}
}
int wmain(int argc,wchar_t** argv){
    auto root=std::filesystem::temp_directory_path()/(L"Contour-WebView-CI-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    bool own=false;HWND window=nullptr;HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try{
        need(SUCCEEDED(com),"COM apartment");need(argc==3,"local HTTP and SOCKS fixture ports");
        auto direct=std::stoul(argv[1]),proxy=std::stoul(argv[2]);need(direct&&direct<=65535&&proxy&&proxy<=65535,"fixture ports");
        std::filesystem::create_directory(root);own=true;
        window=CreateWindowExW(0,L"STATIC",L"Contour browser fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,50,50,680,500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        need(window!=nullptr,"browser test surface");ShowWindow(window,SW_SHOW);
        int result=0;
        {
            NativeBrowser browser(window,WM_APP+51,window);browser.resize(650,450);
            browser.start(root,BrowserMode::web);
            browser.navigate("http://127.0.0.1:"+std::to_string(direct)+"/");
            if(!until([&]{auto s=browser.snapshot();return s.phase==BrowserPhase::unavailable||(s.phase==BrowserPhase::ready&&s.title=="Contour fixture web"&&s.http_code==200);},25))throw std::runtime_error("Ordinary embedded page: "+browser.snapshot().detail);
            if(browser.snapshot().phase==BrowserPhase::unavailable){std::cout<<"SKIP: "<<browser.snapshot().detail<<"\n";result=77;}
            else{
                std::cout<<"PASS actual ordinary embedded HTML title\n"<<std::flush;
                browser.start(root,BrowserMode::tor,static_cast<unsigned short>(proxy));browser.navigate("http://contour-fixture.onion/");
                if(!reached(browser,"Contour fixture tor"))throw std::runtime_error("Tor browser proxy fixture: "+browser.snapshot().detail);
                std::cout<<"PASS actual Tor-mode remote hostname through verified local proxy\n"<<std::flush;
                browser.start(root,BrowserMode::i2p,static_cast<unsigned short>(proxy));browser.navigate("http://contour-fixture.i2p/");
                if(!reached(browser,"Contour fixture i2p"))throw std::runtime_error("I2P browser proxy fixture: "+browser.snapshot().detail);
                browser.navigate("http://contour-fixture.onion/");
                need(browser.snapshot().phase==BrowserPhase::error,"I2P allowed non-I2P hostname");
                std::cout<<"PASS actual I2P-mode remote hostname and foreign host rejected\n"<<std::flush;
                std::cout<<"STOP-SOCKS"<<std::endl;
                std::string next;need(static_cast<bool>(std::getline(std::cin,next))&&next=="CONTINUE","proxy fixture handshake");
                need(until([&]{return browser.snapshot().phase==BrowserPhase::error&&browser.snapshot().detail.find("отключён")!=std::string::npos;},8),"Browser did not close private route after proxy loss");
                browser.close();std::cout<<"PASS private browser refuses fallback after proxy loss\n"<<std::flush;
            }
        }
        DestroyWindow(window);window=nullptr;CoUninitialize();com=E_FAIL;std::error_code ec;std::filesystem::remove_all(root,ec);return result;
    }catch(const std::exception& e){if(window)DestroyWindow(window);if(SUCCEEDED(com))CoUninitialize();std::error_code ec;if(own)std::filesystem::remove_all(root,ec);std::cerr<<"FAIL browser: "<<e.what()<<"\n";return 1;}
}
