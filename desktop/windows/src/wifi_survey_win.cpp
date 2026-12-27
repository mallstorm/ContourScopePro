#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "optional_wlan_win.hpp"
#include <objbase.h>
#include "contour/platform.hpp"
#include "contour/wifi_survey.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <set>
#include <thread>
#include <tuple>
namespace contour {
namespace {
struct Wlan {HANDLE handle=nullptr;DWORD error=0;Wlan(){DWORD version=0;error=wlan_api().open_handle(2,&version,&handle);}~Wlan(){if(handle)wlan_api().close(handle,nullptr);}Wlan(const Wlan&)=delete;};
struct Memory {void* p=nullptr;~Memory(){if(p)wlan_api().free_memory(p);}Memory(const Memory&)=delete;Memory()=default;};
struct Event {HANDLE h=CreateEventW(nullptr,TRUE,FALSE,nullptr);~Event(){if(h)CloseHandle(h);}};
std::string code(DWORD c){return c==ERROR_MOD_NOT_FOUND||c==ERROR_PROC_NOT_FOUND?"WLAN недоступен: системный компонент Wi-Fi отсутствует":c==ERROR_ACCESS_DENIED?"Доступ к Wi-Fi/местоположению запрещён Windows (5)":c==ERROR_SERVICE_NOT_ACTIVE?"Служба WLAN не запущена (1062)":"Windows WLAN: "+std::to_string(c);}
std::string guid_text(const GUID& g){wchar_t b[40]{};auto n=StringFromGUID2(g,b,40);return n?utf8(b):"";}
std::string ssid(const DOT11_SSID& id){return wifi_ssid({id.ucSSID,std::min<std::size_t>(id.uSSIDLength,DOT11_SSID_MAX_LENGTH)});}
std::string bssid(const DOT11_MAC_ADDRESS& id){return wifi_bssid({id,6});}
std::string auth(unsigned a,unsigned cipher,bool enabled){
    if(!enabled)return "Без шифрования";
    switch(a){case 1:return "Open, шифрование включено (cipher "+std::to_string(cipher)+")";case 2:return "WEP (устаревшая)";case 3:return "WPA Enterprise";case 4:return "WPA (PSK)";case 6:return "WPA2 Enterprise";case 7:return "WPA2 (PSK)";case 8:return "WPA3 Enterprise 192";case 9:return "WPA3 (SAE)";case 10:return "OWE";default:return "Защита Windows: "+std::to_string(a);}
}
bool connection(HANDLE handle,const GUID& id,WifiAdapter& row){
    DWORD bytes=0;WLAN_OPCODE_VALUE_TYPE type{};Memory m;
    auto status=wlan_api().query(handle,&id,wlan_intf_opcode_current_connection,nullptr,&bytes,&m.p,&type);
    if(status!=ERROR_SUCCESS||!m.p||bytes<sizeof(WLAN_CONNECTION_ATTRIBUTES)){row.detail=status==ERROR_INVALID_STATE?"Нет активного соединения":code(status);return false;}
    auto& v=*static_cast<WLAN_CONNECTION_ATTRIBUTES*>(m.p);
    if(v.isState!=wlan_interface_state_connected){row.detail="Нет активного соединения";return false;}
    auto& a=v.wlanAssociationAttributes;auto& s=v.wlanSecurityAttributes;
    row.connected_ssid=ssid(a.dot11Ssid);row.connected_bssid=bssid(a.dot11Bssid);row.quality=a.wlanSignalQuality<=100?static_cast<int>(a.wlanSignalQuality):-1;
    row.phy=wifi_phy_name(static_cast<unsigned>(a.dot11PhyType));
    row.security=auth(static_cast<unsigned>(s.dot11AuthAlgorithm),static_cast<unsigned>(s.dot11CipherAlgorithm),s.bSecurityEnabled!=FALSE);
    row.rx_bits=std::uint64_t(a.ulRxRate)*1000;row.tx_bits=std::uint64_t(a.ulTxRate)*1000;row.detail="Подключено";
    return true;
}
struct ScanContext {GUID id{};Event ready;std::atomic<DWORD> result{ERROR_IO_PENDING};};
void WINAPI scan_notification(PWLAN_NOTIFICATION_DATA data,PVOID raw){
    auto* c=static_cast<ScanContext*>(raw);
    if(!data||!c||!IsEqualGUID(data->InterfaceGuid,c->id)||(data->NotificationSource&WLAN_NOTIFICATION_SOURCE_ACM)==0)return;
    DWORD outcome=ERROR_IO_PENDING;
    if(data->NotificationCode==wlan_notification_acm_scan_complete)outcome=ERROR_SUCCESS;
    else if(data->NotificationCode==wlan_notification_acm_scan_fail){
        outcome=ERROR_GEN_FAILURE;if(data->pData&&data->dwDataSize>=sizeof(WLAN_REASON_CODE))std::memcpy(&outcome,data->pData,sizeof(outcome));
        if(!outcome)outcome=ERROR_GEN_FAILURE;
    }
    if(outcome!=ERROR_IO_PENDING){DWORD expected=ERROR_IO_PENDING;if(c->result.compare_exchange_strong(expected,outcome))SetEvent(c->ready.h);}
}
DWORD request_scan(const GUID& id,std::stop_token stop,std::chrono::steady_clock::time_point deadline){
    if(stop.stop_requested())return ERROR_CANCELLED;
    ScanContext ctx;ctx.id=id;if(!ctx.ready.h)return GetLastError();DWORD previous=0;
    // Dedicated handle is destroyed before the callback context; even when
    // unregister fails, no callback can outlive its own WLAN client handle.
    Wlan scan;if(scan.error!=ERROR_SUCCESS)return scan.error;auto handle=scan.handle;
    auto rc=wlan_api().notifications(handle,WLAN_NOTIFICATION_SOURCE_ACM,FALSE,scan_notification,&ctx,nullptr,&previous);
    if(rc!=ERROR_SUCCESS)return rc;
    struct Unregister {HANDLE h;~Unregister(){wlan_api().notifications(h,WLAN_NOTIFICATION_SOURCE_NONE,TRUE,nullptr,nullptr,nullptr,nullptr);}} unregister{handle};
    rc=wlan_api().scan(handle,&id,nullptr,nullptr,nullptr);if(rc!=ERROR_SUCCESS)return rc;
    auto until=std::min(deadline,std::chrono::steady_clock::now()+std::chrono::seconds(8));
    for(;;){
        if(stop.stop_requested())return ERROR_CANCELLED;
        if(std::chrono::steady_clock::now()>=until)return WAIT_TIMEOUT;
        auto wait=WaitForSingleObject(ctx.ready.h,100);
        if(wait==WAIT_OBJECT_0)return ctx.result.load();
        if(wait!=WAIT_TIMEOUT)return GetLastError();
    }
}
}
WifiSnapshot wifi_snapshot(bool active,std::stop_token stop){
    WifiSnapshot result;if(stop.stop_requested()){result.cancelled=true;return result;}
    Wlan wlan;auto deny=[&](DWORD error){if(error==ERROR_ACCESS_DENIED)result.access_denied=true;};
    if(wlan.error!=ERROR_SUCCESS){deny(wlan.error);result.notes.push_back(code(wlan.error));return result;}
    PWLAN_INTERFACE_INFO_LIST list=nullptr;auto rc=wlan_api().enumerate(wlan.handle,nullptr,&list);Memory interfaces;interfaces.p=list;
    if(rc!=ERROR_SUCCESS||!list){deny(rc);result.notes.push_back(code(rc));return result;}
    if(!list->dwNumberOfItems){result.notes.push_back("Windows не сообщает ни одного WLAN-интерфейса");return result;}
    if(list->dwNumberOfItems>64){result.notes.push_back("Некорректное число WLAN-интерфейсов");return result;}
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(24);bool complete=true;
    std::set<std::tuple<std::string,std::string,int>> seen;
    for(DWORD i=0;i<list->dwNumberOfItems;++i){
        if(stop.stop_requested()){result.cancelled=true;break;}
        auto& item=list->InterfaceInfo[i];WifiAdapter adapter;adapter.id=guid_text(item.InterfaceGuid);
        adapter.name=utf8(std::wstring(item.strInterfaceDescription,std::find(item.strInterfaceDescription,item.strInterfaceDescription+WLAN_MAX_NAME_LENGTH,L'\0')));
        if(adapter.name.empty())adapter.name="WLAN";
        if(item.isState==wlan_interface_state_connected)connection(wlan.handle,item.InterfaceGuid,adapter);
        else adapter.detail="Нет активного соединения";
        if(active){
            if(std::chrono::steady_clock::now()>=deadline){complete=false;result.notes.push_back(adapter.name+": бюджет запроса сканирования исчерпан");}
            else{rc=request_scan(item.InterfaceGuid,stop,deadline);
                if(rc!=ERROR_SUCCESS){complete=false;deny(rc);if(rc==ERROR_CANCELLED){result.cancelled=true;break;}result.notes.push_back(adapter.name+": сканирование не подтверждено; "+code(rc));}
            }
        }
        // Re-read association after scanning, since roaming may have occurred.
        if(active){WifiAdapter after;after.id=adapter.id;after.name=adapter.name;connection(wlan.handle,item.InterfaceGuid,after);adapter=std::move(after);}
        result.adapters.push_back(adapter);
        PWLAN_BSS_LIST bss=nullptr;rc=wlan_api().bss(wlan.handle,&item.InterfaceGuid,nullptr,dot11_BSS_type_any,FALSE,nullptr,&bss);Memory data;data.p=bss;
        if(rc!=ERROR_SUCCESS||!bss){complete=false;deny(rc);result.notes.push_back(adapter.name+": "+code(rc));continue;}
        auto total=std::size_t(bss->dwTotalSize),num=std::size_t(bss->dwNumberOfItems),start=offsetof(WLAN_BSS_LIST,wlanBssEntries);
        if(total<start||total>64*1024*1024||num>4096||num>(total-start)/sizeof(WLAN_BSS_ENTRY)){complete=false;result.notes.push_back(adapter.name+": некорректные границы WLAN BSS");continue;}
        for(std::size_t n=0;n<num;++n){
            if(stop.stop_requested()){result.cancelled=true;break;}
            auto& x=bss->wlanBssEntries[n];WifiNetwork net;net.adapter_id=adapter.id;net.ssid=ssid(x.dot11Ssid);net.bssid=bssid(x.dot11Bssid);
            net.mhz=x.ulChCenterFrequency%1000==0&&x.ulChCenterFrequency<=70000000?static_cast<int>(x.ulChCenterFrequency/1000):0;net.channel=wifi_channel(net.mhz);
            net.rssi=x.lRssi>=-127&&x.lRssi<=-1?static_cast<int>(x.lRssi):0;net.quality=x.uLinkQuality<=100?static_cast<int>(x.uLinkQuality):-1;
            FILETIME now{};GetSystemTimeAsFileTime(&now);auto ticks=(std::uint64_t(now.dwHighDateTime)<<32)|now.dwLowDateTime;
            if(x.ullHostTimestamp&&x.ullHostTimestamp<=ticks)net.age_seconds=static_cast<std::int64_t>((ticks-x.ullHostTimestamp)/10000000ull);
            net.phy=wifi_phy_name(static_cast<unsigned>(x.dot11BssPhyType));net.connected=!adapter.connected_bssid.empty()&&net.bssid==adapter.connected_bssid;
            auto offset=start+n*sizeof(WLAN_BSS_ENTRY),ieoff=std::size_t(x.ulIeOffset),iesize=std::size_t(x.ulIeSize);auto privacy=(x.usCapabilityInformation&0x0010)!=0;
            if(!iesize)net.info=wifi_information(net.mhz,privacy,{});
            else if(iesize>2324||ieoff<sizeof(WLAN_BSS_ENTRY)||ieoff>total-offset||iesize>total-offset-ieoff){net.info.malformed=true;net.info.security="Не определено: неверные границы IE";}
            else net.info=wifi_information(net.mhz,privacy,{reinterpret_cast<const std::uint8_t*>(bss)+offset+ieoff,iesize});
            if(!net.bssid.empty()&&seen.emplace(net.adapter_id,net.bssid,net.mhz).second&&result.networks.size()<4096)result.networks.push_back(std::move(net));
        }
    }
    result.fresh_scan=active&&complete&&!result.cancelled;
    std::stable_sort(result.networks.begin(),result.networks.end(),[](const auto& a,const auto& b){if(a.connected!=b.connected)return a.connected;if((a.rssi!=0)!=(b.rssi!=0))return a.rssi!=0;if(a.rssi!=b.rssi)return a.rssi>b.rssi;return a.quality>b.quality;});
    if(active&&!result.fresh_scan)result.notes.push_back("Результаты кеша не являются подтверждённым свежим сканированием");
    return result;
}
WifiSignal wifi_signal(std::string adapter_id){
    WifiSignal out;out.adapter_id=std::move(adapter_id);GUID guid{};try{auto text=wide(out.adapter_id);if(FAILED(CLSIDFromString(text.c_str(),&guid))){out.detail="Некорректный WLAN интерфейс";return out;}}catch(...){out.detail="Некорректный WLAN интерфейс";return out;}
    Wlan wlan;if(wlan.error!=ERROR_SUCCESS){out.detail=code(wlan.error);return out;}
    WifiAdapter before;if(!connection(wlan.handle,guid,before)){out.detail=before.detail;return out;}
    Memory m;DWORD bytes=0;WLAN_OPCODE_VALUE_TYPE type{};auto rc=wlan_api().query(wlan.handle,&guid,wlan_intf_opcode_rssi,nullptr,&bytes,&m.p,&type);std::optional<int> rssi;
    if(rc==ERROR_SUCCESS&&m.p&&bytes>=sizeof(LONG)){auto x=*static_cast<LONG*>(m.p);if(x>=-127&&x<=-1)rssi=static_cast<int>(x);}
    WifiAdapter after;if(!connection(wlan.handle,guid,after)||before.connected_bssid!=after.connected_bssid){out.detail="Соединение изменилось во время измерения";return out;}
    out.bssid=after.connected_bssid;out.ssid=after.connected_ssid;out.rssi=rssi;if(after.quality>=0)out.quality=after.quality;
    out.detail=rssi?"RSSI драйвера":"RSSI недоступен; качество связи Windows отдельно";
    return out;
}
}
