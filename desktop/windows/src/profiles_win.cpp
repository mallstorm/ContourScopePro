#include "contour/profiles_win.hpp"
#include <windows.h>
#include <dpapi.h>
#include <algorithm>
#include <stdexcept>
#include <unordered_set>
namespace contour {
namespace {
constexpr char key[]="gateway-profiles-dpapi-v1";
constexpr std::size_t max_payload=1024*1024, max_profiles=256;
struct Blob {
    DATA_BLOB data{};
    ~Blob(){if(data.pbData){SecureZeroMemory(data.pbData,data.cbData);LocalFree(data.pbData);}}
};
struct ClearString { std::string value; ~ClearString(){if(!value.empty())SecureZeroMemory(value.data(),value.size());} };
[[noreturn]] void damaged(){throw std::runtime_error("Не удалось открыть защищённые профили. Проверьте учётную запись Windows; данные не изменены.");}
std::string to_hex(const DATA_BLOB& b){
    constexpr char hex[]="0123456789abcdef";std::string s;s.reserve(static_cast<std::size_t>(b.cbData)*2);
    for(DWORD i=0;i<b.cbData;i++){auto x=b.pbData[i];s+=hex[x>>4];s+=hex[x&15];}return s;
}
std::vector<BYTE> from_hex(const std::string& s){
    if(s.empty()||s.size()%2||s.size()>4*max_payload)damaged();
    auto digit=[](char c)->unsigned{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;damaged();};
    std::vector<BYTE> b;b.reserve(s.size()/2);for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<BYTE>((digit(s[i])<<4)|digit(s[i+1])));return b;
}
std::vector<std::string> read_profiles(const Store& store){
    auto encrypted=store.get(key);if(encrypted.empty())return {};
    auto bytes=from_hex(encrypted);DATA_BLOB input{static_cast<DWORD>(bytes.size()),bytes.data()};Blob clear;
    if(!CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&clear.data)||clear.data.cbData>max_payload)damaged();
    try{
        ClearString plain{{reinterpret_cast<const char*>(clear.data.pbData),clear.data.cbData}};
        auto j=Json::parse(plain.value);if(!j.is_array()||j.size()>max_profiles)damaged();
        auto result=j.get<std::vector<std::string>>();for(const auto& uri:result){auto p=GatewayProfile::parse(uri);if(p.protocol=="direct")damaged();}
        return result;
    }catch(...){damaged();}
}
void write_profiles(Store& store,const std::vector<std::string>& profiles){
    if(store.readonly())throw std::runtime_error("Хранилище доступно только для чтения");
    if(profiles.size()>max_profiles)throw std::runtime_error("Не больше 256 профилей");
    ClearString plain{Json(profiles).dump()};
    if(plain.value.size()>max_payload)throw std::runtime_error("Хранилище профилей переполнено");
    DATA_BLOB input{static_cast<DWORD>(plain.value.size()),reinterpret_cast<BYTE*>(plain.value.data())};Blob encrypted;
    if(!CryptProtectData(&input,L"Contour Scope Pro profiles",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted.data))throw std::runtime_error("Windows не смогла защитить профиль");
    store.set(key,to_hex(encrypted.data));
}
}
std::vector<SavedProfile> saved_profiles(const Store& store){
    auto uris=read_profiles(store);std::vector<SavedProfile> list;list.reserve(uris.size());
    for(const auto& uri:uris){auto p=GatewayProfile::parse(uri);list.push_back({p.protocol,p.host,p.port});}return list;
}
bool save_profile(Store& store,const std::string& uri){
    auto profile=GatewayProfile::parse(uri);if(profile.protocol=="direct")throw std::invalid_argument("Прямой выход не нужно сохранять");
    auto list=read_profiles(store);const auto config=profile.outbound();
    for(const auto& entry:list)if(GatewayProfile::parse(entry).outbound()==config)return false;
    list.push_back(uri);write_profiles(store,list);return true;
}
GatewayProfile load_profile(const Store& store,std::size_t index){
    const auto list=read_profiles(store);if(index>=list.size())throw std::runtime_error("Профиль не найден");return GatewayProfile::parse(list[index]);
}
void remove_profile(Store& store,std::size_t index){
    auto list=read_profiles(store);if(index>=list.size())throw std::runtime_error("Профиль не найден");
    list.erase(list.begin()+static_cast<std::ptrdiff_t>(index));write_profiles(store,list);
}
SubscriptionReceipt import_profiles(Store& store,const SubscriptionPlan& plan){
    auto list=read_profiles(store);std::unordered_set<std::string> existing;
    for(const auto& entry:list)existing.insert(GatewayProfile::parse(entry).outbound().dump());
    SubscriptionReceipt receipt{0,plan.duplicates,plan.invalid};
    for(const auto& uri:plan.uris){
        auto profile=GatewayProfile::parse(uri);if(profile.protocol=="direct")throw std::invalid_argument("Прямой выход не импортируется");
        if(!existing.insert(profile.outbound().dump()).second){++receipt.duplicates;continue;}
        list.push_back(uri);++receipt.added;
    }
    // One DPAPI write only, so a failed or oversized import preserves all earlier profiles.
    if(receipt.added)write_profiles(store,list);return receipt;
}
}
