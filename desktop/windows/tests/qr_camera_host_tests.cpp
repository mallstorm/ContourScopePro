#include <windows.h>
#include "../src/qr_camera_host_launcher.hpp"
#include "contour_qr_camera_fixture_pin.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>bool until(F f,std::chrono::milliseconds duration=8s){auto until=std::chrono::steady_clock::now()+duration;do{if(f())return true;std::this_thread::sleep_for(20ms);}while(std::chrono::steady_clock::now()<until);return false;}
struct Handle{HANDLE value=nullptr;~Handle(){if(value)CloseHandle(value);}};
std::uint64_t birth(HANDLE p){FILETIME a{},b{},c{},d{};require(GetProcessTimes(p,&a,&b,&c,&d),"exact created process birth");return (static_cast<std::uint64_t>(a.dwHighDateTime)<<32)|a.dwLowDateTime;}
void direct_no_handles(const std::filesystem::path& exe){
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};auto command=L"\""+exe.wstring()+L"\"";require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&si,&pi),"actual production host direct launch");
    Handle p{pi.hProcess},t{pi.hThread};if(WaitForSingleObject(p.value,2000)!=WAIT_OBJECT_0){TerminateProcess(p.value,2);WaitForSingleObject(p.value,1000);throw std::runtime_error("production host waited without private handles");}
    DWORD code=0;require(GetExitCodeProcess(p.value,&code)&&code==2,"production host accepted invocation without private handles");
}
}
int wmain(int argc,wchar_t** argv){try{
    require(argc==3,"owned fixture and production host paths required");std::wstring transient=L"owned-only-device";wipe_qr_device_text(transient);require(transient.empty(),"transient device identity not cleared");QrCameraDevice copy{L"owned-device",L"Owned label"};QrCameraDevice assigned;assigned=copy;QrCameraDevice moved=std::move(assigned);require(moved.id==copy.id&&moved.label==copy.label,"device metadata move/copy changed identity");std::filesystem::path fixture(argv[1]),prod(argv[2]);direct_no_handles(prod);
    bool empty_refused=false;try{(void)QrHostSession::scan(L"");}catch(const std::exception&){empty_refused=true;}require(empty_refused,"production empty device not refused before launch");
    auto native_list=QrHostSession::enumerate();require(until([&]{return native_list.snapshot().finished;},18s),"production pinned enumeration timeout");auto native=native_list.snapshot();require(native.owned_pid&&native.cleanup_confirmed&&!native.forced&&(native.phase==QrHostPhase::completed||native.phase==QrHostPhase::empty||native.phase==QrHostPhase::unavailable),"production pinned read-only enumeration failed transport/ownership");(void)native_list.take_devices();
    auto launch=[&](const std::wstring& id){return QrHostLauncher::start(fixture,CONTOUR_QR_CAMERA_FIXTURE_SHA,false,id);};
    auto list=QrHostLauncher::start(fixture,CONTOUR_QR_CAMERA_FIXTURE_SHA,true,{});require(until([&]{return list.snapshot().finished;}),"owned enumerate timeout");auto ls=list.snapshot();auto devices=list.take_devices();require(ls.phase==QrHostPhase::completed&&ls.cleanup_confirmed&&!ls.forced&&devices.size()==2&&devices[0].id==L"owned-success"&&devices[1].id==L"owned-hang"&&list.take_devices().empty(),"actual owned metadata list single take");
    auto ok=launch(L"owned-success");std::optional<QrCameraFrame> preview;require(until([&]{preview=ok.take_preview();return preview.has_value();}),"actual owned preview missing");require(preview->width==198&&preview->height==198&&preview->luminance.size()==198*198&&preview->luminance[0]==255,"actual owned frame content");preview.reset();
    require(until([&]{return ok.snapshot().finished;}),"owned result timeout");auto complete=ok.snapshot();auto result=ok.take_result();require(complete.phase==QrHostPhase::completed&&complete.cleanup_confirmed&&!complete.forced&&result.hits.size()==1&&result.hits.front().text=="socks5://127.0.0.1:23456"&&ok.take_result().hits.empty()&&!ok.take_preview(),"actual exact decoded result after process/job exit");clear_qr_result(result);
    for(auto id:{L"owned-bad",L"owned-wrong-dimensions",L"owned-replay",L"owned-sequence",L"owned-postdone"}){auto bad=launch(id);require(until([&]{return bad.snapshot().finished;}),"malformed helper timeout");auto b=bad.snapshot();auto result=bad.take_result();const bool preview=bad.take_preview().has_value();const auto hits=result.hits.size();clear_qr_result(result);std::string fixture_case;for(wchar_t ch:std::wstring_view(id))fixture_case.push_back(static_cast<char>(ch));std::cout<<"Owned invalid fixture "<<fixture_case<<" phase="<<static_cast<int>(b.phase)<<" cleanup="<<b.cleanup_confirmed<<" exit="<<b.process_exit_confirmed<<" job_query="<<b.job_query_ok<<" active="<<b.job_active<<" job_error="<<b.job_error<<" stage="<<b.failure_stage<<" forced="<<b.forced<<" pid="<<b.owned_pid<<" hits="<<hits<<" preview="<<preview<<std::endl;require(b.phase==QrHostPhase::failed&&b.cleanup_confirmed&&hits==0&&!preview,"malformed/stale/extra packet not rejected");}
    auto pin=QrHostLauncher::start(fixture,std::string(64,'0'),false,L"owned-success");require(until([&]{return pin.snapshot().finished;}),"wrong digest timeout");require(pin.snapshot().phase==QrHostPhase::failed&&pin.snapshot().owned_pid==0&&pin.snapshot().cleanup_confirmed,"wrong executable digest launched child");
    for(auto id:{L"owned-late",L"owned-hang"}){
        auto session=launch(id);std::optional<QrCameraFrame> frame;require(until([&]{frame=session.take_preview();return frame.has_value();}),"actual owned cancel fixture not running");
        auto active=session.snapshot();Handle exact{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,active.owned_pid)};require(exact.value&&active.owned_birth==birth(exact.value)&&WaitForSingleObject(exact.value,0)==WAIT_TIMEOUT,"exact owned helper process identity");
        frame.reset();auto started=std::chrono::steady_clock::now();session.cancel();require(std::chrono::steady_clock::now()-started<500ms&&!session.take_preview()&&session.take_result().hits.empty(),"cancel blocked or retained frame/result");
        require(until([&]{return session.snapshot().finished;},5s),"owned helper cleanup timeout");auto stopped=session.snapshot();require(stopped.phase==QrHostPhase::cancelled&&stopped.cleanup_confirmed&&WaitForSingleObject(exact.value,0)==WAIT_OBJECT_0&&session.take_result().hits.empty()&&!session.take_preview(),"exact owned process/job not stopped or late result published");
        if(std::wstring_view(id)==L"owned-hang")require(stopped.forced,"hung fixture did not exercise exact job termination");
    }
    auto queued=launch(L"owned-pending");require(until([&]{return queued.snapshot().awaiting_completion;}),"actual staged result packet not received");require(queued.take_result().hits.empty(),"pre-terminal result leaked");queued.cancel();require(until([&]{return queued.snapshot().finished;},5s)&&queued.snapshot().phase==QrHostPhase::cancelled&&queued.snapshot().cleanup_confirmed&&!queued.snapshot().awaiting_completion&&queued.take_result().hits.empty(),"staged result published after exact cancellation");
    auto early=launch(L"owned-success");early.cancel();require(until([&]{return early.snapshot().finished;}),"early exact cancel timeout");require(early.snapshot().phase==QrHostPhase::cancelled&&early.snapshot().cleanup_confirmed&&early.take_result().hits.empty(),"early cancel published result");
    std::cout<<"PASS real private owned QR helper transport, exact pinned hash/handle list/job, actual frame and decoded result only after exit, invalid length/dim/nonce/trailing packet, early/late cancel, forced exact hung child cleanup; production host without inherited handles refused; no hardware activation/network"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"QR host fixture: "<<e.what()<<std::endl;return 1;}}
