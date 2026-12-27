#include <winsock2.h>
#include <ws2tcpip.h> // Required before iphlpapi.h for NETIOAPI interface declarations.
#include <windows.h>
#include <iphlpapi.h>
#include <objbase.h>
#include "contour/route_monitor_win.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
namespace contour {
namespace {
bool valid_guid(const std::string& s){if(s.size()!=36)return false;for(std::size_t i=0;i<s.size();++i){auto c=s[i];if(i==8||i==13||i==18||i==23){if(c!='-')return false;}else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}return true;}
}
std::optional<RouteCounterSample> read_route_adapter(const std::string& guid){
    if(!valid_guid(guid))return {};
    GUID identity{};auto text=L"{"+std::wstring(guid.begin(),guid.end())+L"}";
    if(FAILED(CLSIDFromString(text.c_str(),&identity)))return {};
    MIB_IF_ROW2 row{};if(ConvertInterfaceGuidToLuid(&identity,&row.InterfaceLuid)!=NO_ERROR||GetIfEntry2(&row)!=NO_ERROR||!InlineIsEqualGUID(row.InterfaceGuid,identity))return {};
    return RouteCounterSample{GetTickCount64(),row.InOctets,row.OutOctets,row.InErrors,row.OutErrors,row.InDiscards,row.OutDiscards,row.OperStatus==IfOperStatusUp};
}
struct NativeRouteMonitor::Impl{
    mutable std::mutex mutex;std::condition_variable_any wake;std::string guid;RouteMonitorHistory history;std::jthread worker;
    Impl():worker([this](std::stop_token stop){
        std::unique_lock lock(mutex);
        while(!stop.stop_requested()){
            if(guid.empty()){wake.wait(lock,stop,[&]{return !guid.empty();});continue;}
            auto selected=guid;lock.unlock();std::optional<RouteCounterSample> sample;try{sample=read_route_adapter(selected);}catch(...){}auto time=GetTickCount64();lock.lock();
            if(selected==guid&&!stop.stop_requested())history.observe(sample,time);
            wake.wait_for(lock,stop,std::chrono::seconds(1),[&]{return selected!=guid;});
        }
    }){}
    ~Impl(){worker.request_stop();wake.notify_all();if(worker.joinable())worker.join();}
};
NativeRouteMonitor::NativeRouteMonitor():p_(std::make_unique<Impl>()){}
NativeRouteMonitor::~NativeRouteMonitor()=default;
void NativeRouteMonitor::select(std::string guid){
    if(!guid.empty()&&!valid_guid(guid))guid.clear();
    auto& p=*p_;std::lock_guard lock(p.mutex);if(guid==p.guid)return;p.guid=std::move(guid);
    if(p.guid.empty())p.history.stop();else p.history.start(GetTickCount64());p.wake.notify_all();
}
RouteMonitorSnapshot NativeRouteMonitor::snapshot()const{std::lock_guard lock(p_->mutex);return p_->history.snapshot();}
}
