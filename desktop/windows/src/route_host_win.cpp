#include <windows.h>
#include <shellapi.h>
#include "contour/route_host_win.hpp"
#include "route_pipe_win.hpp"
#include "native_os_win.hpp"
#include <chrono>
#include <mutex>
#include <thread>
namespace contour {
namespace {
struct Launch {routepipe::Handle pipe,process;DWORD pid=0;};
std::wstring parameters(const std::wstring& name,bool fixture){
    return L"--pipe "+name+L" --parent "+std::to_wstring(GetCurrentProcessId())+(fixture?L" --validate":L"");
}
void launch_host(Launch& out,const std::filesystem::path& exe,bool fixture){
    auto name=routepipe::new_name();out.pipe.h=routepipe::server(name);
    auto args=parameters(name,fixture);
    if(!exe.is_absolute()||!std::filesystem::is_regular_file(exe))throw std::runtime_error("Route host executable unavailable");
    if(fixture){
        STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESHOWWINDOW;start.wShowWindow=SW_HIDE;
        PROCESS_INFORMATION proc{};std::wstring cmd=L"\""+exe.wstring()+L"\" "+args;
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NEW_CONSOLE,nullptr,exe.parent_path().c_str(),&start,&proc))throw std::runtime_error("Fixture host launch failed");
        out.process.h=proc.hProcess;out.pid=proc.dwProcessId;CloseHandle(proc.hThread);
    }else{
        // Explicit UAC elevation only for the exact sibling host. No arbitrary command.
        SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);info.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
        info.lpVerb=L"runas";info.lpFile=exe.c_str();info.lpParameters=args.c_str();auto dir=exe.parent_path();info.lpDirectory=dir.c_str();info.nShow=SW_HIDE;
        if(!ShellExecuteExW(&info)||!info.hProcess)throw std::runtime_error(GetLastError()==ERROR_CANCELLED?"Administrator consent cancelled":"Administrator route host launch failed");
        out.process.h=info.hProcess;out.pid=GetProcessId(out.process.h);
    }
    if(!out.pid||routepipe::connect(out.pipe.h,20000)!=routepipe::Io::ok)throw std::runtime_error("Route host private pipe unavailable (same account administrator required)");
    ULONG peer=0;if(!GetNamedPipeClientProcessId(out.pipe.h,&peer)||peer!=out.pid||!routepipe::same_user(peer)||!routepipe::same_path(routepipe::process_path(peer),exe))throw std::runtime_error("Route host peer identity mismatch");
}
std::string get_detail(const Json& response){
    auto detail=response.value("detail","");if(detail.size()>512)detail.resize(512);return detail;
}
}
struct NativeRouteHost::Impl {
    mutable std::mutex mutex;RouteHostPhase phase=RouteHostPhase::off;std::string error,adapter;std::vector<CardPoolTelemetry> pools;ULONGLONG pool_tick=0;bool uncertain=false;std::jthread worker;
    void state(RouteHostPhase value,std::string detail={}){std::lock_guard lock(mutex);phase=value;error=std::move(detail);if(value!=RouteHostPhase::ready){adapter.clear();pools.clear();pool_tick=0;}}
    void ready(std::string guid,std::vector<CardPoolTelemetry> telemetry){std::lock_guard lock(mutex);phase=RouteHostPhase::ready;error.clear();adapter=std::move(guid);pools=std::move(telemetry);pool_tick=GetTickCount64();}
    void pending(bool value){std::lock_guard lock(mutex);uncertain=value;}
};
NativeRouteHost::NativeRouteHost():p_(std::make_unique<Impl>()){}
NativeRouteHost::~NativeRouteHost(){wait_stop();}
void NativeRouteHost::request_stop() noexcept{if(p_->worker.joinable())p_->worker.request_stop();}
void NativeRouteHost::wait_stop()noexcept{request_stop();try{if(p_->worker.joinable())p_->worker.join();}catch(...){}}
bool NativeRouteHost::rollback_confirmed()const{std::lock_guard lock(p_->mutex);return !p_->uncertain;}
RouteHostPhase NativeRouteHost::phase()const{std::lock_guard lock(p_->mutex);return p_->phase;}
std::string NativeRouteHost::error()const{std::lock_guard lock(p_->mutex);return p_->error;}
std::string NativeRouteHost::adapter_guid()const{std::lock_guard lock(p_->mutex);return p_->phase==RouteHostPhase::ready?p_->adapter:std::string{};}
std::vector<CardPoolTelemetry> NativeRouteHost::card_pool_telemetry()const{
    std::lock_guard lock(p_->mutex);const auto now=GetTickCount64();
    if(p_->phase!=RouteHostPhase::ready||!p_->pool_tick||now<p_->pool_tick||now-p_->pool_tick>3500)return {};
    return p_->pools;
}
void NativeRouteHost::start(Json request){
    auto& p=*p_;auto current=phase();
    if(current!=RouteHostPhase::off&&current!=RouteHostPhase::error){routepipe::wipe(request);return;}
    if(!rollback_confirmed()){routepipe::wipe(request);p.state(RouteHostPhase::error,"Previous system route rollback not confirmed");return;}
    if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty()){routepipe::wipe(request);p.state(RouteHostPhase::error,std::move(compatibility));return;}
    if(p.worker.joinable())p.worker.join();
    p.state(RouteHostPhase::awaiting_admin);
    p.worker=std::jthread([&p,request=std::move(request)](std::stop_token stop)mutable{
        try{
            if(stop.stop_requested()){routepipe::wipe(request);p.state(RouteHostPhase::off);return;}
            Launch host;launch_host(host,routepipe::self_path().parent_path()/L"ContourRouteHost.exe",false);
            if(stop.stop_requested()){routepipe::wipe(request);p.state(RouteHostPhase::off);return;}
            p.state(RouteHostPhase::starting);
            auto envelope=Json{{"op","start"},{"plan",std::move(request)}};
            p.pending(true);
            auto sent=routepipe::send_json(host.pipe.h,envelope);routepipe::wipe(envelope);
            if(sent!=routepipe::Io::ok)throw std::runtime_error("Route plan delivery failed");
            auto last_reply=std::chrono::steady_clock::now(),last_ping=last_reply-std::chrono::seconds(2);
            bool received_initial=false;
            while(!stop.stop_requested()){
                auto now=std::chrono::steady_clock::now();
                if(now-last_ping>=std::chrono::seconds(1)){
                    if(routepipe::send_json(host.pipe.h,{{"op","ping"}},2000)!=routepipe::Io::ok)throw std::runtime_error("Route host connection lost");
                    last_ping=now;
                }
                Json response;auto code=routepipe::receive_json(host.pipe.h,response,250);
                if(code==routepipe::Io::ok){
                    last_reply=std::chrono::steady_clock::now();auto status=response.value("state","");
                    if(status=="preparing"&&!received_initial)p.state(RouteHostPhase::starting);
                    else if(status=="starting"){received_initial=true;p.state(RouteHostPhase::starting);}
                    else if(status=="ready"){received_initial=true;auto it=response.find("interface_guid");std::vector<CardPoolTelemetry> telemetry;
                        if(response.contains("card_pools"))try{telemetry=decode_card_pool_telemetry(response.at("card_pools"));}catch(...){telemetry.clear();}
                        p.ready(it!=response.end()&&it->is_string()?it->get<std::string>():std::string{},std::move(telemetry));}
                    else if(status=="error"){if(response.value("rollback_confirmed",false))p.pending(false);p.state(RouteHostPhase::error,get_detail(response));return;}
                    else throw std::runtime_error("Unexpected route host status");
                }else if(code==routepipe::Io::closed||code==routepipe::Io::error)throw std::runtime_error("Route host connection lost; rollback not confirmed");
                if(std::chrono::steady_clock::now()-last_reply>std::chrono::seconds(received_initial?18:35))throw std::runtime_error("Route host response timeout; rollback not confirmed");
            }
            p.state(RouteHostPhase::stopping);
            if(routepipe::send_json(host.pipe.h,{{"op","stop"}},3000)!=routepipe::Io::ok)throw std::runtime_error("Stop request not acknowledged");
            auto until=std::chrono::steady_clock::now()+std::chrono::seconds(received_initial?22:35);
            while(std::chrono::steady_clock::now()<until){
                Json response;auto code=routepipe::receive_json(host.pipe.h,response,400);
                if(code==routepipe::Io::ok){auto status=response.value("state","");
                    if(status=="stopped"){if(WaitForSingleObject(host.process.h,3000)!=WAIT_OBJECT_0)throw std::runtime_error("Route host did not exit");p.pending(false);p.state(RouteHostPhase::off);return;}
                    if(status=="error"){if(response.value("rollback_confirmed",false))p.pending(false);p.state(RouteHostPhase::error,get_detail(response));return;}
                }else if(code==routepipe::Io::closed||code==routepipe::Io::error)break;
            }
            throw std::runtime_error("System route rollback not confirmed");
        }catch(const std::exception& e){routepipe::wipe(request);p.state(RouteHostPhase::error,e.what());}
    });
}
bool validate_route_host_fixture(const std::filesystem::path& helper,Json request,std::string& error){
    try{
        Launch host;launch_host(host,helper,true);
        auto envelope=Json{{"op","start"},{"plan",std::move(request)}};
        auto sent=routepipe::send_json(host.pipe.h,envelope);routepipe::wipe(envelope);
        if(sent!=routepipe::Io::ok)throw std::runtime_error("Fixture plan delivery failed");
        Json response;auto code=routepipe::receive_json(host.pipe.h,response,10000);
        if(code!=routepipe::Io::ok)throw std::runtime_error("Fixture validation response unavailable");
        if(WaitForSingleObject(host.process.h,5000)!=WAIT_OBJECT_0)throw std::runtime_error("Fixture host did not exit");
        DWORD exit=1;GetExitCodeProcess(host.process.h,&exit);
        if(response.value("state","")!="validated"||exit){error=get_detail(response);return false;}
        return true;
    }catch(const std::exception& e){routepipe::wipe(request);error=e.what();return false;}
}
}
