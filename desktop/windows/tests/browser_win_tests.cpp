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
void activate_owned_spa(HWND window){
    // A real trusted user gesture on the owned fixture page. Chromium's history
    // manipulation intervention intentionally skips entries added without activation.
    ShowWindow(window,SW_SHOW);SetForegroundWindow(window);
    need(until([&]{return GetForegroundWindow()==window;},3),"Owned browser fixture not foreground");
    RECT rc{};need(GetClientRect(window,&rc)&&rc.right>150&&rc.bottom>150,"Owned browser fixture bounds");
    POINT point{rc.right/2,rc.bottom/2};need(ClientToScreen(window,&point),"Owned SPA click coordinates");
    auto hit=WindowFromPoint(point);need(hit&&(hit==window||IsChild(window,hit)),"Owned SPA click target covered by another window");
    need(SetCursorPos(point.x,point.y),"Owned SPA cursor");
    INPUT clicks[2]{};clicks[0].type=INPUT_MOUSE;clicks[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;clicks[1].type=INPUT_MOUSE;clicks[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
    need(SendInput(2,clicks,sizeof(INPUT))==2,"Owned trusted click not dispatched");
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
                const auto first_page=browser.confirmed_page_source();need(first_page&&first_page->source==completed.address&&first_page->session&&first_page->navigation,"Actual ordinary CoreWebView2 page source absent");
                const auto proposed=browser_page_bookmark_candidate(first_page->mode,first_page->source);need(proposed&&proposed->url==origin+"/private-path"&&proposed->removed_query_fragment,"Actual page preview did not explicitly identify stripped URL parts");
                need(read_browser_page_bookmarks(ledger).empty()&&ledger.get("browser-page-bookmarks-dpapi-v1").empty(),"Page bookmarks auto-populated without explicit action");
                need(!save_browser_page_bookmark(ledger,*first_page,first_page->source)&&!save_browser_page_bookmark(ledger,*first_page,origin+"/different")&&ledger.get("browser-page-bookmarks-dpapi-v1").empty(),"Unapproved URL was saved");
                need(!browser_page_bookmark_candidate(BrowserMode::web,"https://user:password@example.com/path")&&!browser_page_bookmark_candidate(BrowserMode::web,"http://example.onion/path")&&!browser_page_bookmark_candidate(BrowserMode::web,"http://example.i2p./path")&&!browser_page_bookmark_candidate(BrowserMode::tor,first_page->source)&&!browser_page_bookmark_candidate(BrowserMode::web,"file:///C:/secret"),"Unsafe page bookmark accepted");
                need(save_browser_page_bookmark(ledger,*first_page,proposed->url)&&save_browser_page_bookmark(ledger,*first_page,proposed->url)&&read_browser_page_bookmarks(ledger).size()==1,"Explicit exact duplicate page bookmark");
                browser.navigate(origin+"/second-page");need(!browser.confirmed_page_source(),"Pending navigation reused old page confirmation");if(!reached(browser,"Contour fixture web"))throw std::runtime_error("Owned second bookmark page failed");
                const auto second_page=browser.confirmed_page_source();need(second_page&&second_page->source==origin+"/second-page"&&second_page->navigation!=first_page->navigation&&save_browser_page_bookmark(ledger,*second_page,origin+"/second-page"),"Actual second same-origin page not saved");
                browser.navigate(origin+"/spa-entry");if(!reached(browser,"Contour fixture web"))throw std::runtime_error("Owned SPA bookmark document failed");
                const auto before_spa=browser.confirmed_page_source();need(before_spa&&before_spa->source==origin+"/spa-entry","Initial actual SPA document source missing");
                activate_owned_spa(window);
                need(until([&]{auto current=browser.confirmed_page_source();return current&&current->source==origin+"/spa-current?fixture_token=never_persist#private-fragment"&&current->same_document&&current->navigation==before_spa->navigation&&browser.snapshot().title=="Contour fixture SPA activated";},8),"Actual trusted SPA history location not observed");
                const auto spa=browser.confirmed_page_source();const auto spa_preview=browser_page_bookmark_candidate(spa->mode,spa->source);need(spa_preview&&spa_preview->removed_query_fragment&&spa_preview->url==origin+"/spa-current"&&save_browser_page_bookmark(ledger,*spa,spa_preview->url),"Current actual SPA address was not saved");
                browser.back();const bool back_ok=until([&]{auto page=browser.confirmed_page_source();return page&&page->source==origin+"/spa-entry"&&page->navigation==before_spa->navigation;},8);
                if(!back_ok){auto observed=browser.snapshot();throw std::runtime_error("Actual same-document Back/popstate source not confirmed: phase "+std::to_string(static_cast<int>(observed.phase))+" address "+observed.address+" HTTP "+std::to_string(observed.http_code)+" completed "+std::to_string(observed.completed_navigation)+" detail "+observed.detail);}
                need(browser.snapshot().completed_navigation==before_spa->navigation&&browser.snapshot().http_code==200,"Back invented new HTTP completion");
                browser.forward();const bool forward_ok=until([&]{auto page=browser.confirmed_page_source();return page&&page->source==spa->source&&page->navigation==spa->navigation;},8);
                if(!forward_ok){auto observed=browser.snapshot();throw std::runtime_error("Actual same-document Forward/popstate source not confirmed: phase "+std::to_string(static_cast<int>(observed.phase))+" address "+observed.address+" HTTP "+std::to_string(observed.http_code)+" completed "+std::to_string(observed.completed_navigation)+" detail "+observed.detail);}
                need(browser.snapshot().completed_navigation==spa->navigation&&browser.snapshot().http_code==200,"Forward invented new HTTP completion");
                browser.navigate(origin+"/slow-page");need(!browser.confirmed_page_source(),"New pending document reused old SPA proof");
                const auto pending_until=std::chrono::steady_clock::now()+std::chrono::seconds(1);while(std::chrono::steady_clock::now()<pending_until){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}need(!browser.confirmed_page_source(),"Slow pending page became bookmarkable before completion");std::this_thread::sleep_for(std::chrono::milliseconds(25));}
                browser.stop_loading();const auto cancelled_until=std::chrono::steady_clock::now()+std::chrono::seconds(1);while(std::chrono::steady_clock::now()<cancelled_until){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}need(!browser.confirmed_page_source(),"Cancelled document reused previous successful receipt");std::this_thread::sleep_for(std::chrono::milliseconds(25));}
                browser.navigate(origin+"/second-page");need(reached(browser,"Contour fixture web"),"Actual navigation after cancellation failed");const auto recovered=browser.confirmed_page_source();need(recovered&&recovered->source==origin+"/second-page"&&recovered->navigation!=spa->navigation,"Fresh actual document receipt not recovered after cancellation");
                {Store reopened(ledger_dir,true);const auto pages=read_browser_page_bookmarks(reopened);need(pages.size()==3&&pages[0].url==origin+"/spa-current"&&pages[1].url==origin+"/second-page"&&pages[2].url==origin+"/private-path","Exact DPAPI page bookmark reopen lost separate same-origin pages");const auto ciphertext=reopened.get("browser-page-bookmarks-dpapi-v1");need(ciphertext.find(origin)==std::string::npos&&ciphertext.find("never_persist")==std::string::npos&&ciphertext.find("private-path")==std::string::npos,"Plaintext bookmark path/token persisted");need(reopened.get("browser-site-ledger-dpapi-v1")==before_private,"Page bookmark changed origin history/favorites");}
                need(remove_browser_page_bookmark(ledger,origin+"/second-page")&&!remove_browser_page_bookmark(ledger,origin+"/second-page")&&read_browser_page_bookmarks(ledger).size()==2,"Exact independent bookmark removal");
                const auto before_private_pages=ledger.get("browser-page-bookmarks-dpapi-v1");
                std::cout<<"PASS actual WebView2 separate same-origin and SPA page sources, Back/Forward/popstate and cancelled document fail-closed, explicit preview/query stripping, DPAPI exact bookmark reopen/duplicate/removal, no origin ledger mutation\n"<<std::flush;
                // Only the disposable, explicitly created ordinary profile. Never run on an external browser.
                BrowserDataReceipt lost{BrowserDataPhase::clearing,BrowserDataKind::site_data,7,""};
                lost.abandon();need(lost.phase==BrowserDataPhase::uncertain&&!lost.complete(7,true)&&!lost.complete(8,true),"Missing/stale callback promoted to success");
                BrowserDataReceipt unsupported{BrowserDataPhase::preparing,BrowserDataKind::history,9,""};unsupported.abandon();need(unsupported.phase==BrowserDataPhase::failed&&!unsupported.complete(9,true),"Unsubmitted clear promoted to success");
                browser.navigate(origin+"/data-seed");need(reached(browser,"Contour data seeded"),"Owned cookies/localStorage not seeded");
                auto check_clear=[&](BrowserDataKind kind){
                    need(browser.clear_browser_data(kind),"Profile clear refused: "+browser.browser_data_receipt().detail);
                    need(browser.browser_data_receipt().pending(),"Clear did not enter actual pending phase");browser.navigate(origin+"/clear-blocked");browser.back();browser.forward();browser.reload();
                    need(until([&]{browser.snapshot();return !browser.browser_data_receipt().pending();},35),"Clear completion timeout");
                    auto receipt=browser.browser_data_receipt();need(receipt.phase==BrowserDataPhase::succeeded&&receipt.operation&&receipt.kind==kind,"Actual API callback failed: "+receipt.detail);
                    need(!browser.confirmed_page_source()&&browser.snapshot().address=="about:blank","Clear did not invalidate previous page proof");
                };
                // A late explicit external override cannot authorize an operation on any profile.
                need(SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER",L"C:\\not-contour-owned"),"Fixture override");
                const auto refused=!browser.clear_browser_data(BrowserDataKind::site_data);SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER",nullptr);
                need(refused&&browser.browser_data_receipt().phase==BrowserDataPhase::refused,"External UDF override accepted");
                browser.navigate(origin+"/data-check");need(reached(browser,"Contour data exists"),"Declined/refused data clear mutated actual cookie/storage");
                browser.navigate(origin+"/cache-one");need(reached(browser,"Contour cache ready"),"Owned cache initial resource");
                browser.navigate(origin+"/cache-two");need(reached(browser,"Contour cache ready"),"Owned cache second resource");
                check_clear(BrowserDataKind::disk_cache);
                browser.navigate(origin+"/cache-three");need(reached(browser,"Contour cache ready"),"Owned resource after disk-cache callback");
                browser.navigate(origin+"/data-check");need(reached(browser,"Contour data exists"),"Disk cache clear unexpectedly removed cookies/localStorage");
                check_clear(BrowserDataKind::site_data);
                browser.navigate(origin+"/data-check");need(reached(browser,"Contour data absent"),"Cookies/localStorage survived actual site-data clear");
                check_clear(BrowserDataKind::history);need(!browser.snapshot().can_back&&!browser.snapshot().can_forward,"History clear left old navigation controls enabled");
                need(ledger.get("browser-site-ledger-dpapi-v1")==before_private&&ledger.get("browser-page-bookmarks-dpapi-v1")==before_private_pages,"WebView2 clear touched independent Contour ledger");
                std::cout<<"PASS actual isolated WebView2 cache/site data/history callbacks, cookie+localStorage before/after, external UDF refused, history stack disabled, independent ledger unchanged; missing/stale callback guard\n"<<std::flush;
                browser.start(root,BrowserMode::tor,static_cast<unsigned short>(proxy));browser.navigate("http://xcoesgyw3ulahljraxbdfg3lloesn3lcbuyw3awzosyka6ujtgcvymqd.onion/");
                if(!reached(browser,"Contour fixture tor"))throw std::runtime_error("Tor browser proxy fixture: "+browser.snapshot().detail);
                need(!browser.clear_browser_data(BrowserDataKind::site_data)&&browser.browser_data_receipt().phase==BrowserDataPhase::refused,"Private WebView data clear permitted");need(!browser.confirmed_page_source()&&!record_browser_visit(ledger,browser.snapshot())&&!save_browser_favorite(ledger,browser.snapshot())&&ledger.get("browser-site-ledger-dpapi-v1")==before_private&&ledger.get("browser-page-bookmarks-dpapi-v1")==before_private_pages,"Actual Tor page entered ordinary protected history or bookmarks");std::cout<<"PASS actual Tor-mode remote hostname through verified local proxy\n"<<std::flush;
                browser.start(root,BrowserMode::i2p,static_cast<unsigned short>(proxy));browser.navigate("http://contour-fixture.i2p/");
                if(!reached(browser,"Contour fixture i2p"))throw std::runtime_error("I2P browser proxy fixture: "+browser.snapshot().detail);
                need(!browser.clear_browser_data(BrowserDataKind::history)&&browser.browser_data_receipt().phase==BrowserDataPhase::refused,"I2P clear permitted");need(!browser.confirmed_page_source()&&!record_browser_visit(ledger,browser.snapshot())&&!save_browser_favorite(ledger,browser.snapshot())&&ledger.get("browser-site-ledger-dpapi-v1")==before_private&&ledger.get("browser-page-bookmarks-dpapi-v1")==before_private_pages,"Actual I2P page entered ordinary protected history or bookmarks");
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
