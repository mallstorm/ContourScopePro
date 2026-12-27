#include "contour/radio_win.hpp"
#include "contour/radio_survey.hpp"
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.networking.connectivity.h>
#include <cstring>
#include <cstdio>
#include <cwchar>
#include <utility>
namespace contour {
namespace {
namespace NC=ABI::Windows::Networking::Connectivity;
template<class T>struct Com{T* p=nullptr;~Com(){if(p)p->Release();}T** put(){if(p){p->Release();p=nullptr;}return &p;}T* operator->()const{return p;}explicit operator bool()const{return p!=nullptr;}};
struct Apartment{bool uninit=false;Apartment(){auto hr=RoInitialize(RO_INIT_MULTITHREADED);if(SUCCEEDED(hr))uninit=true;else if(hr!=RPC_E_CHANGED_MODE)throw std::runtime_error("WinRT: ошибка инициализации системного интерфейса");}~Apartment(){if(uninit)RoUninitialize();}};
struct HString{HSTRING value{};explicit HString(const wchar_t* text){if(FAILED(WindowsCreateString(text,static_cast<UINT32>(wcslen(text)),&value)))throw std::runtime_error("WinRT: не удалось создать имя класса");}~HString(){if(value)WindowsDeleteString(value);}};
std::string code(const char* stage,HRESULT hr){char hex[20]{};std::snprintf(hex,sizeof(hex),"0x%08lX",static_cast<unsigned long>(hr));return std::string(stage)+" · "+hex;}
void verify(HRESULT hr,const char* stage){if(FAILED(hr))throw std::runtime_error(code(stage,hr));}
}
MobileRadioSnapshot read_mobile_radio(){
    Apartment apartment;HString cls(L"Windows.Networking.Connectivity.NetworkInformation");Com<NC::INetworkInformationStatics> info;
    HRESULT hr=RoGetActivationFactory(cls.value,__uuidof(NC::INetworkInformationStatics),reinterpret_cast<void**>(info.put()));
    if(hr==REGDB_E_CLASSNOTREG||hr==E_NOINTERFACE||hr==HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND))throw RadioUnavailable(code("Windows NetworkInformation отсутствует",hr));
    verify(hr,"Windows NetworkInformation");if(!info)throw std::runtime_error("Windows: пустой интерфейс NetworkInformation");
    Com<__FIVectorView_1_Windows__CNetworking__CConnectivity__CConnectionProfile> profiles;
    verify(info->GetConnectionProfiles(profiles.put()),"Windows: перечисление профилей");if(!profiles)throw std::runtime_error("Windows: пустой список профилей");
    UINT32 count=0;verify(profiles->get_Size(&count),"Windows: размер списка профилей");
    if(count>4096)throw std::runtime_error("Windows: слишком много сетевых профилей");
    MobileRadioSnapshot result;result.profiles_examined=count;
    for(UINT32 i=0;i<count;++i){
        Com<NC::IConnectionProfile> profile;if(FAILED(profiles->GetAt(i,profile.put()))||!profile){++result.unclassified;continue;}
        Com<NC::IConnectionProfile2> p2;if(FAILED(profile->QueryInterface(__uuidof(NC::IConnectionProfile2),reinterpret_cast<void**>(p2.put())))||!p2){++result.unclassified;continue;}
        boolean is_wwan=0;if(FAILED(p2->get_IsWwanConnectionProfile(&is_wwan))){++result.unclassified;continue;}if(!is_wwan)continue;
        MobileRadioProfile row;
        NC::NetworkConnectivityLevel level{};if(SUCCEEDED(profile->GetNetworkConnectivityLevel(&level)))row.connectivity=static_cast<int>(level);
        Com<__FIReference_1_byte> bars;if(SUCCEEDED(p2->GetSignalBars(bars.put()))&&bars){BYTE raw=0;if(SUCCEEDED(bars->get_Value(&raw)))row.bars=radio_signal_bars(raw);}
        Com<NC::IWwanConnectionProfileDetails> details;if(SUCCEEDED(p2->get_WwanConnectionProfileDetails(details.put()))&&details){
            NC::WwanNetworkRegistrationState registration{};if(SUCCEEDED(details->GetNetworkRegistrationState(&registration)))row.registration=static_cast<int>(registration);
            NC::WwanDataClass data_class{};if(SUCCEEDED(details->GetCurrentDataClass(&data_class)))row.data_class=static_cast<std::uint32_t>(data_class);
        }
        // Only a transient key for graph continuity; no profile name, SIM/subscriber IDs or APN.
        Com<NC::INetworkAdapter> adapter;if(SUCCEEDED(profile->get_NetworkAdapter(adapter.put()))&&adapter){
            GUID key{};if(SUCCEEDED(adapter->get_NetworkAdapterId(&key))){std::array<std::uint8_t,16> bytes{};static_assert(sizeof(key)==16);std::memcpy(bytes.data(),&key,16);if(bytes!=std::array<std::uint8_t,16>{})row.adapter_key=bytes;}
        }
        result.mobile.push_back(std::move(row));
    }
    return result;
}
}
