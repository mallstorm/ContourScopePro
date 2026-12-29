#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>
#include "contour/browser_win.hpp"
#include "contour/browser_history_win.hpp"
#include <chrono>
#include <array>
#include <vector>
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

void verify_bridge(unsigned short upstream){
    BrowserProxyBridge bridge;bridge.start(BrowserMode::tor,upstream);
    struct Socket {SOCKET s=::socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}} sock;
    need(sock.s!=INVALID_SOCKET,"Probe socket");
    DWORD timeout=2000;setsockopt(sock.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(bridge.port());
    need(connect(sock.s,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"Owned bridge connection");
    auto write=[&](const void* data,int size){auto p=static_cast<const char*>(data);while(size){int n=send(sock.s,p,size,0);need(n>0,"Bridge send");p+=n;size-=n;}};
    auto read=[&](void* data,int size){auto p=static_cast<char*>(data);while(size){int n=recv(sock.s,p,size,0);need(n>0,"Bridge response");p+=n;size-=n;}};
    unsigned char greeting[]={5,1,0};write(greeting,3);std::array<unsigned char,2> response{};read(response.data(),2);need(response[0]==5&&response[1]==0,"Bridge greeting");
    auto host=bridge.probe_host();std::vector<unsigned char> request={5,1,0,3,static_cast<unsigned char>(host.size())};request.insert(request.end(),host.begin(),host.end());request.push_back(0);request.push_back(80);
    write(request.data(),static_cast<int>(request.size()));std::array<unsigned char,10> ack{};read(ack.data(),10);need(ack[0]==5&&ack[1]==0,"Bridge accepted challenge");
    auto http="GET / HTTP/1.1\r\nHost: "+host+"\r\nConnection: close\r\n\r\n";write(http.data(),static_cast<int>(http.size()));
    std::string received;std::array<char,1024> buffer{};while(received.size()<8192){int n=recv(sock.s,buffer.data(),static_cast<int>(buffer.size()),0);if(n<=0)break;received.append(buffer.data(),n);}
    need(received.find(bridge.probe_title())!=std::string::npos&&bridge.probe_observed(),"Real bridge challenge HTML");
    std::cout<<"PASS direct owned SOCKS bridge and HTTP challenge independently of WebView2\n";
}
bool reached(NativeBrowser& b,const std::string& title){
    until([&]{auto s=b.snapshot();return s.phase==BrowserPhase::error||s.phase==BrowserPhase::unavailable||(s.phase==BrowserPhase::ready&&s.title==title&&s.http_code==200);},65);
    auto s=b.snapshot();return s.phase==BrowserPhase::ready&&s.title==title&&s.http_code==200;
}
}
int wmain(int argc,wchar_t** argv){
    auto root=std::filesystem::temp_directory_path()/(L"Contour-WebView-CI-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    bool own=false;HWND window=nullptr;HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try{
        need(SUCCEEDED(com),"COM apartment");need(argc==3,"local HTTP and SOCKS fixture ports");
        auto direct=std::stoul(argv[1]),proxy=std::stoul(argv[2]);need(direct&&direct<=65535&&proxy&&proxy<=65535,"fixture ports");
        verify_bridge(static_cast<unsigned short>(proxy));
        std::filesystem::create_directory(root);own=true;
        window=CreateWindowExW(0,L"STATIC",L"Contour browser fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,50,50,680,500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        need(window!=nullptr,"browser test surface");ShowWindow(window,SW_SHOW);
        int result=0;
        {
            NativeBrowser browser(window,WM_APP+51,window);browser.resize(650,450);
            browser.start(root,BrowserMode::web);
            const auto origin="http://127.0.0.1:"+std::to_string(direct);browser.navigate(origin+"/private-path?fixture_token=never_persist#private-fragment");
            if(!until([&]{auto s=browser.snapshot();return s.phase==BrowserPhase::unavailable||s.phase==BrowserPhase::error||(s.phase==BrowserPhase::ready&&s.title=="Contour fixture web"&&s.http_code==200);},65))throw std::runtime_error("Ordinary embedded page: "+browser.snapshot().detail);
            if(browser.snapshot().phase==BrowserPhase::error)throw std::runtime_error("Ordinary embedded page: "+browser.snapshot().detail);
            if(browser.snapshot().phase==BrowserPhase::unavailable){std::cout<<"SKIP: "<<browser.snapshot().detail<<"\n";result=77;}
            else{
                need(browser_runtime_version().has_value(),"Actual WebView2 runtime version query missing");std::cout<<"PASS actual ordinary embedded HTML title\n"<<std::flush;
                const auto ledger_dir=root/L"History-fixture";Store ledger(ledger_dir);
                const auto completed=browser.snapshot();need(completed.completed_navigation&&completed.address.find("never_persist")!=std::string::npos,"Actual completed navigation receipt absent");
                need(!read_browser_ledger(ledger).history_enabled&&!record_browser_visit(ledger,completed)&&ledger.get("browser-site-ledger-dpapi-v1").empty(),"History wrote before explicit opt-in");
                need(browser_ledger_origin(BrowserMode::web,completed.address)==origin&&!browser_ledger_origin(BrowserMode::web,"https://user:password@example.com/secret")&&!browser_ledger_origin(BrowserMode::web,"https://example.onion/x")&&!browser_ledger_origin(BrowserMode::i2p,completed.address),"Origin sanitization or private-mode rejection failed");
                need(save_browser_favorite(ledger,completed)&&!read_browser_ledger(ledger).history_enabled,"Explicit favorite must not enable history");
                set_browser_history_enabled(ledger,true);need(record_browser_visit(ledger,completed)&&record_browser_visit(ledger,completed),"Opted-in actual web receipt was not saved");
                {Store reopened(ledger_dir,true);const auto saved=read_browser_ledger(reopened);need(saved.history_enabled&&saved.history.size()==1&&saved.history.front().origin==origin&&saved.favorites.size()==1&&saved.favorites.front().origin==origin,"DPAPI ledger reopen lost actual origin");const auto ciphertext=reopened.get("browser-site-ledger-dpapi-v1");need(ciphertext.find("never_persist")==std::string::npos&&ciphertext.find(origin)==std::string::npos,"Plaintext site or token persisted");}
                const auto before_private=ledger.get("browser-site-ledger-dpapi-v1");
                std::cout<<"PASS opt-in ordinary origin-only protected history and explicit favorite\n"<<std::flush;
                browser.start(root,BrowserMode::tor,static_cast<unsigned short>(proxy));browser.navigate("http://xcoesgyw3ulahljraxbdfg3lloesn3lcbuyw3awzosyka6ujtgcvymqd.onion/");
                if(!reached(browser,"Contour fixture tor"))throw std::runtime_error("Tor browser proxy fixture: "+browser.snapshot().detail);
                need(!record_browser_visit(ledger,browser.snapshot())&&!save_browser_favorite(ledger,browser.snapshot())&&ledger.get("browser-site-ledger-dpapi-v1")==before_private,"Actual Tor page entered ordinary protected ledger");std::cout<<"PASS actual Tor-mode remote hostname through verified local proxy\n"<<std::flush;
                browser.start(root,BrowserMode::i2p,static_cast<unsigned short>(proxy));browser.navigate("http://contour-fixture.i2p/");
                if(!reached(browser,"Contour fixture i2p"))throw std::runtime_error("I2P browser proxy fixture: "+browser.snapshot().detail);
                need(!record_browser_visit(ledger,browser.snapshot())&&!save_browser_favorite(ledger,browser.snapshot())&&ledger.get("browser-site-ledger-dpapi-v1")==before_private,"Actual I2P page entered ordinary protected ledger");
                set_browser_history_enabled(ledger,false);const auto disabled=ledger.get("browser-site-ledger-dpapi-v1");need(!record_browser_visit(ledger,completed)&&ledger.get("browser-site-ledger-dpapi-v1")==disabled,"Disabled history saved another ordinary visit");clear_browser_history(ledger);{Store reopened(ledger_dir,true);const auto saved=read_browser_ledger(reopened);need(!saved.history_enabled&&saved.history.empty()&&saved.favorites.size()==1&&saved.favorites.front().origin==origin,"History clear affected unrelated favorites or preference");}
                need(remove_browser_favorite(ledger,origin)&&read_browser_ledger(ledger).favorites.empty(),"Explicit favorite removal failed");
                std::cout<<"PASS private Tor/I2P exclusion, disable, clear and independent favorite removal\n"<<std::flush;
                browser.navigate("http://xcoesgyw3ulahljraxbdfg3lloesn3lcbuyw3awzosyka6ujtgcvymqd.onion/");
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
