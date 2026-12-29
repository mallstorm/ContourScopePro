#include <windows.h>
#include <shellapi.h>
#include "contour/route_host_win.hpp"
#include "contour/tunnel_run_win.hpp"
#include "route_pipe_win.hpp"
#include "native_os_win.hpp"
#include <chrono>
#include <mutex>
#include <thread>
#include <set>
namespace contour {
namespace {
struct Launch {routepipe::Handle pipe,process;DWORD pid=0;};
std::wstring parameters(const std::wstring& name,bool fixture,bool recover,bool protocol,bool terminal){
    return L"--pipe "+name+L" --parent "+std::to_wstring(GetCurrentProcessId())+(fixture?(protocol?(terminal?L" --protocol-error-fixture":L" --protocol-fixture"):L" --validate"):recover?L" --recover":L"");
}
void launch_host(Launch& out,const std::filesystem::path& exe,bool fixture,bool recover=false,bool protocol=false,bool terminal=false){
    auto name=routepipe::new_name();out.pipe.h=routepipe::server(name);
    auto args=parameters(name,fixture,recover,protocol,terminal);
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
std::uint64_t process_creation(HANDLE h){FILETIME c{},e{},k{},u{};if(!h||!GetProcessTimes(h,&c,&e,&k,&u))return 0;return (static_cast<std::uint64_t>(c.dwHighDateTime)<<32)|c.dwLowDateTime;}
std::string host_exit(HANDLE process,DWORD wait_ms){if(!process)return "host process unavailable";const auto waited=WaitForSingleObject(process,wait_ms);DWORD code=0;if(waited==WAIT_OBJECT_0&&GetExitCodeProcess(process,&code))return "host exit="+std::to_string(code);return "host exit not observed";}
std::string get_detail(const Json& response){
    auto detail=response.value("detail","");if(detail.size()>768)detail.resize(768);return detail;
}
}
struct NativeRouteHost::Impl {
    mutable std::mutex mutex;RouteHostPhase phase=RouteHostPhase::off;std::string error,adapter,stage;Json rollback=Json::object();std::vector<CardPoolTelemetry> pools;std::vector<RouteTrafficRow> traffic;ULONGLONG pool_tick=0;bool uncertain=false;std::jthread worker;
    void state(RouteHostPhase value,std::string detail={}){std::lock_guard lock(mutex);phase=value;error=std::move(detail);if(value!=RouteHostPhase::ready){adapter.clear();pools.clear();traffic.clear();pool_tick=0;}}
    void ready(std::string guid,std::vector<CardPoolTelemetry> telemetry,std::vector<RouteTrafficRow> rows){std::lock_guard lock(mutex);phase=RouteHostPhase::ready;error.clear();adapter=std::move(guid);pools=std::move(telemetry);traffic=std::move(rows);pool_tick=GetTickCount64();}
    void pending(bool value){std::lock_guard lock(mutex);uncertain=value;}
    void observation(std::string next,Json receipt=Json::object()){std::lock_guard lock(mutex);if(!next.empty())stage=std::move(next);if(receipt.is_object()&&!receipt.empty())rollback=std::move(receipt);}
    void reset_receipt(){std::lock_guard lock(mutex);stage="awaiting-admin";rollback=Json::object();}
};
NativeRouteHost::NativeRouteHost():p_(std::make_unique<Impl>()){}
NativeRouteHost::~NativeRouteHost(){wait_stop();}
void NativeRouteHost::request_stop() noexcept{if(p_->worker.joinable())p_->worker.request_stop();}
void NativeRouteHost::wait_stop()noexcept{request_stop();try{if(p_->worker.joinable())p_->worker.join();}catch(...){}}
bool NativeRouteHost::rollback_confirmed()const{std::lock_guard lock(p_->mutex);return !p_->uncertain;}
RouteHostPhase NativeRouteHost::phase()const{std::lock_guard lock(p_->mutex);return p_->phase;}
std::string NativeRouteHost::error()const{std::lock_guard lock(p_->mutex);return p_->error;}
std::string NativeRouteHost::stage()const{std::lock_guard lock(p_->mutex);return p_->stage;}
Json NativeRouteHost::rollback_status()const{std::lock_guard lock(p_->mutex);return p_->rollback;}
bool NativeRouteHost::accept_verified_recovery(const Json& assessment){auto yes=[&](const char* key){auto it=assessment.find(key);return it!=assessment.end()&&it->is_boolean()&&it->get<bool>();};if(!yes("confirmed")||!yes("baseline_valid")||!yes("host_absent")||!yes("route_children_absent")||!yes("adapter_absent")||!yes("routes_match")||!yes("dns_match")||!yes("wfp_match")||!yes("ordinary_https"))return false;std::lock_guard lock(p_->mutex);if(p_->phase!=RouteHostPhase::off&&p_->phase!=RouteHostPhase::error)return false;p_->uncertain=false;p_->rollback=assessment;p_->stage="read-only-recovery-verified";return true;}
std::string NativeRouteHost::adapter_guid()const{std::lock_guard lock(p_->mutex);return p_->phase==RouteHostPhase::ready?p_->adapter:std::string{};}
std::vector<CardPoolTelemetry> NativeRouteHost::card_pool_telemetry()const{
    std::lock_guard lock(p_->mutex);const auto now=GetTickCount64();
    if(p_->phase!=RouteHostPhase::ready||!p_->pool_tick||now<p_->pool_tick||now-p_->pool_tick>3500)return {};
    return p_->pools;
}
std::vector<RouteTrafficRow> NativeRouteHost::route_traffic()const{
    std::lock_guard lock(p_->mutex);const auto now=GetTickCount64();
    if(p_->phase!=RouteHostPhase::ready||!p_->pool_tick||now<p_->pool_tick||now-p_->pool_tick>3500)return {};
    return p_->traffic;
}
void NativeRouteHost::start(Json request,std::function<bool(const Json&)> persist_baseline){
    auto& p=*p_;auto current=phase();
    if(current!=RouteHostPhase::off&&current!=RouteHostPhase::error){routepipe::wipe(request);return;}
    if(!rollback_confirmed()){routepipe::wipe(request);p.state(RouteHostPhase::error,"Previous system route rollback not confirmed");return;}
    if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty()){routepipe::wipe(request);p.state(RouteHostPhase::error,std::move(compatibility));return;}
    if(p.worker.joinable())p.worker.join();p.reset_receipt();p.state(RouteHostPhase::awaiting_admin);
    p.worker=std::jthread([&p,request=std::move(request),persist_baseline=std::move(persist_baseline)](std::stop_token stop)mutable{
        Launch host;Json baseline;std::string abort_reason;bool acknowledged=false;
        auto finish_response=[&](const Json& response,bool stopping){
            const auto status=response.value("state","");const auto proof=response.value("rollback",Json::object());auto yes=[&](const char* key){auto it=proof.find(key);return it!=proof.end()&&it->is_boolean()&&it->get<bool>();};const bool restored=response.value("rollback_confirmed",false)&&yes("restored")&&(yes("no_mutation")||(acknowledged&&yes("core_exited")&&yes("adapter_absent")&&yes("routes_match")&&yes("dns_match")&&yes("wfp_match")));auto detail=get_detail(response);auto stage=response.value("stage","");
            p.observation(stage,proof);if(restored)p.pending(false);
            if(host.pipe.h)routepipe::send_json(host.pipe.h,{{"op","final-ack"}},1000);
            const auto exit=host_exit(host.process.h,5000);
            if(status=="stopped"&&restored&&abort_reason.empty()){p.state(RouteHostPhase::off,detail.empty()?std::string{}:detail+"; "+exit);return;}
            if(!abort_reason.empty())detail=abort_reason+(detail.empty()?"":"; "+detail);
            if(detail.empty())detail=stopping?"Route stop not confirmed":"Route host reported failure";
            p.state(RouteHostPhase::error,(stage.empty()?"":stage+": ")+detail+"; "+exit);
        };
        try{
            if(stop.stop_requested()){routepipe::wipe(request);p.state(RouteHostPhase::off);return;}
            std::set<std::string> expected_traffic_cards;
            if(request.contains("cards")&&request["cards"].is_array())for(const auto& card:request["cards"])if(card.is_object()&&card.value("mode","")!="block"&&card.contains("card_id")&&card["card_id"].is_string()){auto id=card["card_id"].get<std::string>();if(valid_route_card_id(id))expected_traffic_cards.insert(std::move(id));}
            launch_host(host,routepipe::self_path().parent_path()/L"ContourRouteHost.exe",false);
            if(stop.stop_requested()){routepipe::wipe(request);p.state(RouteHostPhase::off);return;}
            p.state(RouteHostPhase::starting);p.observation("plan-delivery");
            auto envelope=Json{{"op","start"},{"plan",std::move(request)}};p.pending(true);
            auto sent=routepipe::send_json(host.pipe.h,envelope);routepipe::wipe(envelope);
            if(sent!=routepipe::Io::ok)throw std::runtime_error("Route plan delivery failed");
            auto last_reply=std::chrono::steady_clock::now(),last_ping=last_reply;
            bool received_initial=false;
            while(!stop.stop_requested()&&abort_reason.empty()){
                auto now=std::chrono::steady_clock::now();
                if(now-last_ping>=std::chrono::seconds(1)){
                    if(routepipe::send_json(host.pipe.h,{{"op","ping"}},2000)!=routepipe::Io::ok){Json final;if(routepipe::receive_json(host.pipe.h,final,1000)==routepipe::Io::ok&&(final.value("state","")=="error"||final.value("state","")=="stopped")){finish_response(final,false);return;}throw std::runtime_error("Route host ping failed; private pipe lost");}
                    last_ping=now;
                }
                Json response;auto code=routepipe::receive_json(host.pipe.h,response,250);
                if(code==routepipe::Io::ok){
                    last_reply=std::chrono::steady_clock::now();auto status=response.value("state","");p.observation(response.value("stage",""),response.value("rollback",Json::object()));
                    if(status=="baseline"){
                        if(acknowledged||!response.contains("receipt")||!valid_route_recovery_baseline(response.at("receipt"))||response.at("receipt").at("host_pid").get<DWORD>()!=host.pid||response.at("receipt").at("host_created").get<std::uint64_t>()!=process_creation(host.process.h))throw std::runtime_error("Route recovery receipt identity invalid");
                        baseline=response.at("receipt");bool saved=false;try{saved=persist_baseline&&persist_baseline(baseline);}catch(...){saved=false;}
                        if(!saved){abort_reason="Recovery baseline could not be saved; tunnel not authorized";break;}
                        if(routepipe::send_json(host.pipe.h,{{"op","baseline-ack"},{"guid",baseline.at("guid")}},3000)!=routepipe::Io::ok)throw std::runtime_error("Recovery baseline acknowledgement delivery failed");
                        acknowledged=true;p.observation("baseline-acknowledged");
                    }else if(status=="preparing"&&!received_initial)p.state(RouteHostPhase::starting);
                    else if(status=="starting"&&acknowledged){received_initial=true;p.state(RouteHostPhase::starting);}
                    else if(status=="stopping"&&acknowledged){received_initial=true;p.state(RouteHostPhase::stopping,get_detail(response));}
                    else if(status=="ready"&&acknowledged){received_initial=true;auto it=response.find("interface_guid");if(it==response.end()||!it->is_string()||it->get<std::string>()!=baseline.at("guid").get<std::string>())throw std::runtime_error("Ready adapter GUID differs from acknowledged recovery receipt");std::vector<CardPoolTelemetry> telemetry;
                        if(response.contains("card_pools"))try{telemetry=decode_card_pool_telemetry(response.at("card_pools"));}catch(...){telemetry.clear();}
                        std::vector<RouteTrafficRow> traffic;if(response.contains("route_traffic"))try{traffic=decode_route_traffic(response.at("route_traffic"));for(const auto& row:traffic)for(const auto& id:row.card_ids)if(!expected_traffic_cards.contains(id))throw std::runtime_error("Foreign route traffic card");}catch(...){traffic.clear();}
                        p.ready(it->get<std::string>(),std::move(telemetry),std::move(traffic));}
                    else if(status=="error"||status=="stopped"){finish_response(response,false);return;}
                    else throw std::runtime_error("Unexpected route host status before durable baseline or invalid host reply");
                }else if(code==routepipe::Io::closed||code==routepipe::Io::error)throw std::runtime_error("Route host connection lost; private pipe receive closed or failed");
                if(std::chrono::steady_clock::now()-last_reply>std::chrono::seconds(received_initial?18:35))throw std::runtime_error("Route host response timeout");
            }
            p.state(RouteHostPhase::stopping);p.observation("stop-requested");
            if(routepipe::send_json(host.pipe.h,{{"op","stop"}},3000)!=routepipe::Io::ok)throw std::runtime_error("Stop request delivery failed");
            auto until=std::chrono::steady_clock::now()+std::chrono::seconds(45);
            while(std::chrono::steady_clock::now()<until){
                Json response;auto code=routepipe::receive_json(host.pipe.h,response,400);
                if(code==routepipe::Io::ok){auto status=response.value("state","");p.observation(response.value("stage",""),response.value("rollback",Json::object()));if(status=="stopped"||status=="error"){finish_response(response,true);return;}}
                else if(code==routepipe::Io::closed||code==routepipe::Io::error)break;
            }
            throw std::runtime_error("System route rollback reply missing");
        }catch(const std::exception& e){
            routepipe::wipe(request);std::string detail=e.what();if(host.pipe.h&&host.pipe.h!=INVALID_HANDLE_VALUE){CloseHandle(host.pipe.h);host.pipe.h=nullptr;}
            if(host.process.h){p.state(RouteHostPhase::stopping,"Private host connection lost; waiting for owned host cleanup");p.observation("host-exit-wait");detail+="; "+host_exit(host.process.h,25000);}
            if(!baseline.is_null()&&!baseline.empty()){auto assessed=assess_route_recovery(baseline,true);p.observation("read-only-recovery-assessment",assessed);if(assessed.value("confirmed",false)){p.pending(false);detail+="; baseline restored by read-only verification";}else detail+="; rollback not independently confirmed";}
            p.state(RouteHostPhase::error,std::move(detail));
        }
    });
}
Json inspect_route_recovery_elevated(const Json& receipt,std::string& error){
    try{Launch host;launch_host(host,routepipe::self_path().parent_path()/L"ContourRouteHost.exe",false,true);if(routepipe::send_json(host.pipe.h,{{"op","recover"},{"receipt",receipt}})!=routepipe::Io::ok)throw std::runtime_error("Read-only recovery request failed");Json response;if(routepipe::receive_json(host.pipe.h,response,18000)!=routepipe::Io::ok)throw std::runtime_error("Read-only recovery response unavailable");if(response.value("state","")!="recovery"||!response.contains("assessment")||!response.at("assessment").is_object())throw std::runtime_error("Read-only recovery response invalid");auto assessment=response.at("assessment");if(WaitForSingleObject(host.process.h,5000)!=WAIT_OBJECT_0)throw std::runtime_error("Read-only recovery host did not exit");DWORD code=1;GetExitCodeProcess(host.process.h,&code);if(code)throw std::runtime_error("Read-only recovery host exit "+std::to_string(code));return assessment;}catch(const std::exception& e){error=e.what();return Json::object();}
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
bool validate_route_recovery_protocol_fixture(const std::filesystem::path& helper,Json request,int scenario,std::string& error){
    try{wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true")throw std::runtime_error("Disposable CI protocol fixture only");
        if(scenario<0||scenario>3)throw std::runtime_error("Invalid protocol fixture scenario");Launch host;launch_host(host,helper,true,false,true,scenario==3);auto envelope=Json{{"op","start"},{"plan",std::move(request)}};auto sent=routepipe::send_json(host.pipe.h,envelope);routepipe::wipe(envelope);if(sent!=routepipe::Io::ok)throw std::runtime_error("Protocol fixture plan delivery failed");
        Json first;if(routepipe::receive_json(host.pipe.h,first,15000)!=routepipe::Io::ok||first.value("state","")!="baseline"||!first.contains("receipt"))throw std::runtime_error("Protocol fixture baseline absent");auto baseline=first.at("receipt");if(!valid_route_recovery_baseline(baseline)||baseline.at("host_pid").get<DWORD>()!=host.pid||baseline.at("host_created").get<std::uint64_t>()!=process_creation(host.process.h))throw std::runtime_error("Protocol fixture baseline host identity");
        if(scenario==0){CloseHandle(host.pipe.h);host.pipe.h=nullptr;if(WaitForSingleObject(host.process.h,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Unacknowledged host did not exit after pipe loss");}
        else{
            if(routepipe::send_json(host.pipe.h,{{"op","baseline-ack"},{"guid",baseline.at("guid")}})!=routepipe::Io::ok)throw std::runtime_error("Protocol fixture acknowledgement failed");
            int replies=0;bool terminal=false;const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(std::chrono::steady_clock::now()<until){
                if(routepipe::send_json(host.pipe.h,{{"op","ping"}},1000)!=routepipe::Io::ok)throw std::runtime_error("Protocol fixture heartbeat send failed");Json status;auto code=routepipe::receive_json(host.pipe.h,status,1500);
                if(code==routepipe::Io::ok){const auto kind=status.value("state","");if(kind=="ready")throw std::runtime_error("Unauthenticated fixture prematurely reported ready");if(status.value("stage","")=="protocol-fixture-delayed-worker"){++replies;if(scenario==2)break;if(scenario==1&&replies>=3)break;}if(kind=="error"){terminal=scenario==3&&status.value("stage","")=="protocol-fixture-terminal-error"&&status.value("detail","")=="Owned protocol fixture terminal transition"&&status.value("rollback_confirmed",false)&&status.at("rollback").value("no_mutation",false);routepipe::send_json(host.pipe.h,{{"op","final-ack"}},1000);break;}}
                else if(code==routepipe::Io::closed||code==routepipe::Io::error)throw std::runtime_error("Protocol fixture heartbeat pipe closed before final receipt");
            }
            if(scenario==3){if(!terminal||replies<1||WaitForSingleObject(host.process.h,3000)!=WAIT_OBJECT_0)throw std::runtime_error("Terminal supervisor transition lost final receipt");}
            else if(scenario==2){if(replies<1)throw std::runtime_error("Post-ack fixture never started");CloseHandle(host.pipe.h);host.pipe.h=nullptr;if(WaitForSingleObject(host.process.h,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Acknowledged host did not stop after pipe loss");}
            else{if(replies<2)throw std::runtime_error("Pipe not responsive while supervisor worker delayed");if(routepipe::send_json(host.pipe.h,{{"op","stop"}})!=routepipe::Io::ok)throw std::runtime_error("Protocol fixture stop request failed");bool stopped=false;const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(std::chrono::steady_clock::now()<deadline){Json status;auto code=routepipe::receive_json(host.pipe.h,status,500);if(code==routepipe::Io::ok&&status.value("state","")=="stopped"){stopped=status.value("rollback_confirmed",false)&&status.at("rollback").value("no_mutation",false);routepipe::send_json(host.pipe.h,{{"op","final-ack"}},1000);break;}if(code==routepipe::Io::closed||code==routepipe::Io::error)break;}if(!stopped||WaitForSingleObject(host.process.h,3000)!=WAIT_OBJECT_0)throw std::runtime_error("Protocol fixture stop not confirmed");}
        }
        auto assessment=assess_route_recovery(baseline,false);if(!assessment.value("confirmed",false))throw std::runtime_error("Protocol fixture changed actual baseline or host survived");return true;
    }catch(const std::exception& e){routepipe::wipe(request);error=e.what();return false;}
}

}
