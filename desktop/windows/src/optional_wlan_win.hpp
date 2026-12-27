#pragma once
// WLAN is an optional Windows Server feature. Resolve only the trusted system DLL
// on demand; never let the loader require it just to start the application.
#include <windows.h>
#include <wlanapi.h>
namespace contour {
class OptionalWlanApi {
    HMODULE module_=nullptr;
    DWORD error_=ERROR_MOD_NOT_FOUND;
public:
    decltype(&::WlanOpenHandle) open=nullptr;
    decltype(&::WlanCloseHandle) close=nullptr;
    decltype(&::WlanEnumInterfaces) enumerate=nullptr;
    decltype(&::WlanQueryInterface) query=nullptr;
    decltype(&::WlanFreeMemory) free_memory=nullptr;
    decltype(&::WlanRegisterNotification) notifications=nullptr;
    decltype(&::WlanScan) scan=nullptr;
    decltype(&::WlanGetNetworkBssList) bss=nullptr;
    // false is a deterministic no-library fixture, not a production setting.
    explicit OptionalWlanApi(bool load=true)noexcept {
        if(!load)return;
        module_=LoadLibraryExW(L"wlanapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module_){error_=GetLastError();return;}
#define CONTOUR_WLAN_BIND(member,name) member=reinterpret_cast<decltype(member)>(GetProcAddress(module_,#name))
        CONTOUR_WLAN_BIND(open,WlanOpenHandle);
        CONTOUR_WLAN_BIND(close,WlanCloseHandle);
        CONTOUR_WLAN_BIND(enumerate,WlanEnumInterfaces);
        CONTOUR_WLAN_BIND(query,WlanQueryInterface);
        CONTOUR_WLAN_BIND(free_memory,WlanFreeMemory);
        CONTOUR_WLAN_BIND(notifications,WlanRegisterNotification);
        CONTOUR_WLAN_BIND(scan,WlanScan);
        CONTOUR_WLAN_BIND(bss,WlanGetNetworkBssList);
#undef CONTOUR_WLAN_BIND
        if(!open||!close||!enumerate||!query||!free_memory||!notifications||!scan||!bss){
            // Do not expose stale function pointers on an incomplete module.
            FreeLibrary(module_);module_=nullptr;error_=ERROR_PROC_NOT_FOUND;
            open=nullptr;close=nullptr;enumerate=nullptr;query=nullptr;free_memory=nullptr;notifications=nullptr;scan=nullptr;bss=nullptr;
        }else error_=ERROR_SUCCESS;
    }
    ~OptionalWlanApi(){if(module_)FreeLibrary(module_);}
    OptionalWlanApi(const OptionalWlanApi&)=delete;
    OptionalWlanApi& operator=(const OptionalWlanApi&)=delete;
    bool available()const noexcept{return module_&&error_==ERROR_SUCCESS;}
    DWORD error()const noexcept{return error_;}
    DWORD open_handle(DWORD version,PDWORD negotiated,PHANDLE handle)const noexcept{
        if(!available()){if(handle)*handle=nullptr;return error_;}
        return open(version,nullptr,negotiated,handle);
    }
};
inline const OptionalWlanApi& wlan_api(){static const OptionalWlanApi instance;return instance;}
}
