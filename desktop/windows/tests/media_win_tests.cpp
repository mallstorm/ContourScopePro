#include "contour/media_win.hpp"
#include "media_fixture.hpp"
#include <ole2.h>
#include <chrono>
#include <functional>
#include <iostream>
#include <thread>
using namespace contour;
constexpr UINT notification=WM_APP+20;
NativeMedia* player=nullptr;
LRESULT CALLBACK window(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){if(message==notification&&player){player->native_event(wp,static_cast<DWORD>(lp));return 0;}return DefWindowProcW(hwnd,message,wp,lp);}
bool until(const std::function<bool()>& predicate,int seconds=10){auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);do{MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}if(player)player->poll();if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(10));}while(std::chrono::steady_clock::now()<end);return false;}
int main(int argc,char** argv){if(argc>2)return 2;HWND hwnd=nullptr;std::filesystem::path fixture;
 try{
  if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))throw std::runtime_error("COM STA");WNDCLASSW wc{};wc.lpfnWndProc=window;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"ContourMediaFixture";RegisterClassW(&wc);
  hwnd=CreateWindowW(wc.lpszClassName,L"Media fixture",WS_OVERLAPPEDWINDOW,0,0,640,480,nullptr,nullptr,wc.hInstance,nullptr);if(!hwnd)throw std::runtime_error("Fixture window");
  auto surface=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE,0,0,640,360,hwnd,nullptr,wc.hInstance,nullptr);
  fixture=std::filesystem::temp_directory_path()/(L"ContourMedia-"+std::to_wstring(GetCurrentProcessId())+L".wav");media_wav_fixture(fixture);
  int result=0;{
   NativeMedia media(hwnd,notification,surface);player=&media;auto require=[](bool ok,const char* text){if(!ok)throw std::runtime_error(text);};
   require(!media.open(L"https://127.0.0.1/fixture.wav"),"URL must be rejected");require(!media.open(L"\\\\localhost\\share\\fixture.wav"),"UNC must be rejected before opening");require(!media.open(L"C:\\fixture.wav:stream"),"ADS must be rejected");
   require(!media.open_url("file:///C:/Windows/win.ini"),"network opener rejects file scheme");
   require(!media.open_url("https://user:password@example.test/x"),"network opener rejects URL userinfo");
   media.volume(0);
   if(!media.open(fixture)&&media.state().phase==MediaPhase::unavailable){std::cout<<"SKIP: "<<media.state().error<<"\n";result=77;}
   else{
    require(until([&]{return media.state().phase==MediaPhase::ready||media.state().phase==MediaPhase::failed||media.state().phase==MediaPhase::unavailable;},25),"CANPLAY timeout");if(media.state().phase==MediaPhase::failed)throw std::runtime_error(media.state().error);
    if(media.state().phase==MediaPhase::unavailable){require(media.state().error.find("Core Audio: 0")!=std::string::npos,"Unexpected asynchronous unavailable");std::cout<<"SKIP: independently confirmed zero active render endpoints; real playback NOT verified.\n";result=77;}
    else{
    require(media.state().phase==MediaPhase::ready,"No native ready event");require(media.state().duration>=7.9&&media.state().duration<=8.1,"WAV duration");require(!media.state().first_frame,"Audio must not claim video first frame");
    require(media.play(),"Play request");require(until([&]{return media.state().phase==MediaPhase::playing&&media.state().position>0.05;}),"Native clock did not advance");
    require(media.pause(),"Pause request");require(until([&]{return media.state().phase==MediaPhase::paused;}),"Native pause event");
    require(media.seek(4),"Seek request");require(until([&]{return media.state().phase==MediaPhase::paused&&media.state().position>=3.9;}),"Native seeked position");
    auto old=media.state().generation;media.close();media.native_event(old,13);require(media.state().phase==MediaPhase::closed,"Late callback after close");
    require(media.open(fixture),"Reopen fixture");require(until([&]{return media.state().phase==MediaPhase::ready;},25),"Reopen CANPLAY");media.close();
    std::cout<<"PASS actual IMFMediaEngine WAV open/clock/play/pause/seek/reopen; no video/first-frame claim\n";
    if(argc==2){require(std::string(argv[1]).starts_with("http://127.0.0.1:"),"Owned loopback media fixture only");
        require(media.open_url(argv[1]),"Open owned HTTP audio");require(until([&]{return media.state().phase==MediaPhase::ready||media.state().phase==MediaPhase::failed||media.state().phase==MediaPhase::unavailable;},35),"Remote media ready timeout");
        require(media.state().phase==MediaPhase::ready&&media.state().remote,"Remote media must reach native ready");
        require(media.play(),"Play HTTP media");require(until([&]{return media.state().phase==MediaPhase::playing&&media.state().position>0.05;}),"HTTP audio clock did not advance");
        media.close();require(media.state().phase==MediaPhase::closed,"HTTP media cleanup");std::cout<<"PASS owned HTTP media real native playback\n";
    }
    }
   }player=nullptr;
  }
  DestroyWindow(hwnd);hwnd=nullptr;std::filesystem::remove(fixture);CoUninitialize();return result;
 }catch(const std::exception& e){player=nullptr;if(hwnd)DestroyWindow(hwnd);if(!fixture.empty()){std::error_code ec;std::filesystem::remove(fixture,ec);}std::cerr<<"FAIL native media: "<<e.what()<<"\n";return 1;}
}
