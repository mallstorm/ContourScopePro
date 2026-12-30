#include "contour/profiles_win.hpp"
#include "contour/protected_settings.hpp"
#include <windows.h>
#include "sha256_bytes_win.hpp"
#include <array>
#include <algorithm>
#include <stdexcept>
#include <unordered_set>
namespace contour {
namespace {
constexpr char key[]="gateway-profiles-dpapi-v1";
constexpr std::size_t max_profiles=256;
std::vector<std::string> read_profiles(const Store& store){
    try{auto j=read_protected_setting(store,key);if(!j.is_array()||j.size()>max_profiles)throw std::runtime_error("schema");
        auto result=j.get<std::vector<std::string>>();for(const auto& uri:result){auto p=GatewayProfile::parse(uri);if(p.protocol=="direct")throw std::runtime_error("direct");}return result;
    }catch(...){throw std::runtime_error("Не удалось открыть защищённые профили. Данные не изменены.");}
}
void write_profiles(Store& store,const std::vector<std::string>& profiles){
    if(profiles.size()>max_profiles)throw std::runtime_error("Не больше 256 профилей");
    write_protected_setting(store,key,Json(profiles));
}
}
std::string profile_id(const GatewayProfile& p){
    // Logical profile identity is stable across Xray JSON schema updates. This ID is not exported.
    auto fields=Json::array({p.protocol,p.host,p.port,p.user,p.password,p.sni,p.flow,p.transport,p.security,p.fingerprint,p.server_key,p.short_id,p.spider_path,p.transport_host,p.transport_path,p.service,p.mode,p.alpn});
    if(p.protocol=="hysteria2")fields.push_back(p.obfs_password);if(p.protocol=="wireguard")fields.push_back(p.wireguard);if(p.requires_singbox())fields.push_back(p.singbox);auto secret=fields.dump();
    std::array<unsigned char,32> digest{};
    const bool ok=sha256_bytes_win(secret,digest);
    if(!secret.empty())SecureZeroMemory(secret.data(),secret.size());
    if(!ok)throw std::runtime_error("Не удалось определить идентификатор профиля");
    std::string id;for(auto x:digest){id+="0123456789abcdef"[x>>4];id+="0123456789abcdef"[x&15];}return id;
}
std::string load_profile_uri_by_id(const Store& store,const std::string& id){
    for(const auto& uri:read_profiles(store)){auto p=GatewayProfile::parse(uri);if(profile_id(p)==id)return uri;}
    throw std::runtime_error("Сохранённый сервер удалён");
}
GatewayProfile load_profile_by_id(const Store& store,const std::string& id){
    auto uri=load_profile_uri_by_id(store,id);auto profile=GatewayProfile::parse(uri);if(!uri.empty())SecureZeroMemory(uri.data(),uri.size());return profile;
}
std::vector<SavedProfile> saved_profiles(const Store& store){
    auto uris=read_profiles(store);std::vector<SavedProfile> list;list.reserve(uris.size());
    for(const auto& uri:uris){auto p=GatewayProfile::parse(uri);list.push_back({p.protocol,p.host,p.port,profile_id(p)});}return list;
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
void remove_profile_by_id(Store& store,const std::string& id){
    auto list=read_profiles(store);auto at=std::find_if(list.begin(),list.end(),[&](const auto& entry){return profile_id(GatewayProfile::parse(entry))==id;});
    if(at==list.end())throw std::runtime_error("Профиль не найден");list.erase(at);write_profiles(store,list);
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
