#include "contour/network_scope_win.hpp"
#include "contour/lan_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "sha256_bytes_win.hpp"
#include <iphlpapi.h>
#include <netioapi.h>
#include <objbase.h>
#include <netlistmgr.h>
#include <map>
#include <set>
#include <algorithm>
#include <array>
#include <sstream>
#include <cstring>
namespace contour {
namespace {
std::string guid_text(const GUID& guid){const GUID empty{};if(IsEqualGUID(guid,empty))return {};wchar_t value[40]{};if(!StringFromGUID2(guid,value,40))return {};return utf8(value);}
std::string digest(std::string_view raw){if(raw.empty())return {};std::array<unsigned char,32> bytes{};if(!sha256_bytes_win(raw,bytes))return {};std::string out;for(auto c:bytes){out+="0123456789abcdef"[c>>4];out+="0123456789abcdef"[c&15];}return out;}
template<class T>struct Com{T* p=nullptr;~Com(){if(p)p->Release();}};
std::map<std::string,std::set<std::string>> network_profiles(){
    std::map<std::string,std::set<std::string>> out;
    const auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);struct Apartment{HRESULT hr;~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}} apartment{hr};
    if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE)return out;
    Com<INetworkListManager> manager; if(FAILED(CoCreateInstance(CLSID_NetworkListManager,nullptr,CLSCTX_INPROC_SERVER|CLSCTX_LOCAL_SERVER,IID_INetworkListManager,reinterpret_cast<void**>(&manager.p)))||!manager.p)return out;
    Com<IEnumNetworkConnections> connections;if(FAILED(manager.p->GetNetworkConnections(&connections.p))||!connections.p)return out;
    for(unsigned i=0;i<=128;++i){
        Com<INetworkConnection> connection;ULONG fetched=0;auto next=connections.p->Next(1,&connection.p,&fetched);if(next==S_FALSE)break;if(FAILED(next)||fetched!=1||!connection.p||i==128)return {};
        VARIANT_BOOL connected=VARIANT_FALSE;if(FAILED(connection.p->get_IsConnected(&connected)))return {};if(connected!=VARIANT_TRUE)continue;
        GUID adapter{},network{};Com<INetwork> profile;
        if(FAILED(connection.p->GetAdapterId(&adapter))||FAILED(connection.p->GetNetwork(&profile.p))||!profile.p||FAILED(profile.p->GetNetworkId(&network)))return {};
        const auto a=guid_text(adapter),n=guid_text(network);if(a.empty()||n.empty())return {};out[a].insert(n);
    }
    return out;
}
std::string numeric(const SOCKADDR* a){if(!a)return {};char out[INET6_ADDRSTRLEN]{};if(a->sa_family==AF_INET){if(InetNtopA(AF_INET,const_cast<IN_ADDR*>(&reinterpret_cast<const sockaddr_in*>(a)->sin_addr),out,sizeof(out)))return out;}else if(a->sa_family==AF_INET6){if(InetNtopA(AF_INET6,const_cast<IN6_ADDR*>(&reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr),out,sizeof(out)))return out;}return {};}
std::string adapter_signature(const Adapter& a,const std::string& guid,const std::map<std::string,std::set<std::string>>& profiles){
    auto it=profiles.find(guid);if(guid.empty()||it==profiles.end()||it->second.size()!=1||!a.up)return {};
    // Hash only; the NLM network GUID never leaves this local observation.
    Json j={{"interface",guid},{"network",*it->second.begin()},{"addresses",a.addresses},{"dns",a.dns},{"gateway",a.gateway}};
    return digest(j.dump());
}
}
std::string network_interface_guid(unsigned index){NET_LUID luid{};GUID guid{};if(!index||ConvertInterfaceIndexToLuid(index,&luid)!=NO_ERROR||ConvertInterfaceLuidToGuid(&luid,&guid)!=NO_ERROR)return {};return guid_text(guid);}
std::string NetworkScopeSnapshot::scope_digest(const LanScope& s)const{
    const auto key=lan_scope_receipt_key(s);for(const auto& row:lan)if(!key.empty()&&row.key==key)return row.digest;return {};
}
bool NetworkScopeSnapshot::owns_exact_scope(const LanScope& s)const noexcept{try{auto key=lan_scope_receipt_key(s);return !key.empty()&&std::any_of(scopes.begin(),scopes.end(),[&](const auto& current){return lan_scope_receipt_key(current)==key;});}catch(...){return false;}}
bool NetworkScopeSnapshot::has_local_socket_source(const std::string& ip)const noexcept{
    try{
        auto normalized=[](std::string value)->std::optional<std::array<unsigned char,16>>{
            auto zone=value.find('%');if(zone!=std::string::npos)value.resize(zone);std::array<unsigned char,16> out{};IN_ADDR v4{};IN6_ADDR v6{};
            if(InetPtonA(AF_INET,value.c_str(),&v4)==1){out[10]=out[11]=0xff;std::memcpy(out.data()+12,&v4,4);return out;}
            if(InetPtonA(AF_INET6,value.c_str(),&v6)==1){std::memcpy(out.data(),&v6,16);return out;}return {};
        };
        const auto wanted=normalized(ip);if(!wanted)return false;unsigned matches=0;
        for(const auto& a:adapters)if(a.up){std::istringstream stream(a.addresses);std::string item;bool matched=false;while(stream>>item){auto slash=item.find('/');if(slash!=std::string::npos)item.resize(slash);if(normalized(item)==wanted)matched=true;}if(matched)++matches;}
        return matches==1;
    }catch(...){return false;}
}
NetworkScopeSnapshot observe_network_scope(bool include_route_table) noexcept{
    NetworkScopeSnapshot out;out.observed_ms=GetTickCount64();
    try{WSADATA wsa{};if(WSAStartup(MAKEWORD(2,2),&wsa))return out;struct Cleanup{~Cleanup(){WSACleanup();}} wsa_cleanup;
        out.observed_when=utc_now();out.adapters=local_adapters();auto profiles=network_profiles();out.scopes=local_lan_scopes();
        std::map<unsigned,std::pair<std::string,std::string>> signatures;
        for(const auto& a:out.adapters)if(a.up&&(a.index||a.ipv6_index)){
            auto index=a.index?a.index:a.ipv6_index;auto guid=network_interface_guid(index);auto stamp=adapter_signature(a,guid,profiles);
            if(!stamp.empty()){
                MIB_IF_ROW2 link{};link.InterfaceIndex=index;if(GetIfEntry2(&link)==NO_ERROR&&link.InterfaceAndOperStatusFlags.HardwareInterface&&(a.type==IF_TYPE_ETHERNET_CSMACD||a.type==IF_TYPE_IEEE80211||a.type==243||a.type==244))out.profile_available=true;
                if(a.index)signatures.emplace(a.index,std::pair{guid,stamp});if(a.ipv6_index)signatures.emplace(a.ipv6_index,std::pair{guid,stamp});
            }
        }
        for(const auto& s:out.scopes){auto it=signatures.find(s.interface_index);auto key=lan_scope_receipt_key(s);if(it!=signatures.end()&&!key.empty()&&it->second.first==s.guid)out.lan.push_back({key,digest(Json::array({key,it->second.second}).dump())});}
        if(!include_route_table){out.observed_ms=GetTickCount64();out.observed_when=utc_now();return out;}
        // Exact effective/default route inventory: only passive Windows table queries,
        // never claim the socket was egressed physically or bypassed a tunnel.
        PMIB_IPFORWARD_TABLE2 routes=nullptr;if(GetIpForwardTable2(AF_UNSPEC,&routes)!=NO_ERROR||!routes)return out;
        struct Free{PMIB_IPFORWARD_TABLE2 p;~Free(){FreeMibTable(p);}} cleanup{routes};if(routes->NumEntries>65536)return out;
        std::set<std::string> rows,selected,all_routes;bool physical_default_profile=false;std::map<unsigned,std::string> route_guids;std::map<std::pair<unsigned,unsigned>,ULONG> route_metrics;
        for(ULONG i=0;i<routes->NumEntries;++i){const auto& row=routes->Table[i];
            auto it=route_guids.find(row.InterfaceIndex);if(it==route_guids.end())it=route_guids.emplace(row.InterfaceIndex,network_interface_guid(row.InterfaceIndex)).first;const auto& guid=it->second;if(guid.empty())return out;
            const auto family=row.DestinationPrefix.Prefix.si_family;auto destination=numeric(reinterpret_cast<const sockaddr*>(&row.DestinationPrefix.Prefix));auto next_hop=numeric(reinterpret_cast<const sockaddr*>(&row.NextHop));
            if((family!=AF_INET&&family!=AF_INET6)||destination.empty()||next_hop.empty())return out;
            auto metric_key=std::pair{static_cast<unsigned>(row.InterfaceIndex),static_cast<unsigned>(family)};auto metric=route_metrics.find(metric_key);if(metric==route_metrics.end()){MIB_IPINTERFACE_ROW iface{};InitializeIpInterfaceEntry(&iface);iface.Family=family;iface.InterfaceLuid=row.InterfaceLuid;if(GetIpInterfaceEntry(&iface)!=NO_ERROR)return out;metric=route_metrics.emplace(metric_key,iface.Metric).first;}
            // Include every bounded IPv4/IPv6 route, including more-specific/host
            // routes that can change the actual HTTP peer path. Only hashes leave memory.
            all_routes.insert(Json::array({family,guid,row.InterfaceLuid.Value,destination,row.DestinationPrefix.PrefixLength,next_hop,row.Metric,metric->second,row.Protocol,row.Origin}).dump());
            if(row.DestinationPrefix.PrefixLength)continue;
            if(family==AF_INET)for(const auto& scope:out.scopes)if(scope.hardware&&scope.interface_index==row.InterfaceIndex&&scope.guid==guid){
                auto key=lan_scope_receipt_key(scope);if(!key.empty())out.gateway_routes.push_back({std::move(key),next_hop,static_cast<std::uint64_t>(row.Metric)+metric->second});
            }
            MIB_IPINTERFACE_ROW iface{};InitializeIpInterfaceEntry(&iface);iface.Family=row.DestinationPrefix.Prefix.si_family;iface.InterfaceLuid=row.InterfaceLuid;if(GetIpInterfaceEntry(&iface)!=NO_ERROR)return out;
            auto hop=numeric(reinterpret_cast<const sockaddr*>(&row.NextHop));auto a=std::find_if(out.adapters.begin(),out.adapters.end(),[&](const auto& q){return q.index==row.InterfaceIndex||q.ipv6_index==row.InterfaceIndex;});if(a==out.adapters.end()||!a->up)continue;
            auto known=signatures.find(row.InterfaceIndex);if(known!=signatures.end()){MIB_IF_ROW2 physical{};physical.InterfaceIndex=row.InterfaceIndex;if(GetIfEntry2(&physical)==NO_ERROR&&physical.InterfaceAndOperStatusFlags.HardwareInterface&&(a->type==IF_TYPE_ETHERNET_CSMACD||a->type==IF_TYPE_IEEE80211||a->type==243||a->type==244))physical_default_profile=true;}rows.insert(Json::array({guid,row.DestinationPrefix.Prefix.si_family,row.Metric,iface.Metric,hop,a->addresses,a->dns,a->gateway,known==signatures.end()?"":known->second.second}).dump());
        }
        std::sort(out.gateway_routes.begin(),out.gateway_routes.end(),[](const auto& a,const auto& b){if(a.key!=b.key)return a.key<b.key;if(a.metric!=b.metric)return a.metric<b.metric;return a.address<b.address;});out.gateway_routes.erase(std::unique(out.gateway_routes.begin(),out.gateway_routes.end()),out.gateway_routes.end());out.gateway_inventory_complete=true;
        for(auto family:{AF_INET,AF_INET6}){SOCKADDR_INET dest{},source{};dest.si_family=static_cast<ADDRESS_FAMILY>(family);if(family==AF_INET)InetPtonA(AF_INET,"203.0.113.9",&dest.Ipv4.sin_addr);else InetPtonA(AF_INET6,"2001:db8::1234",&dest.Ipv6.sin6_addr);MIB_IPFORWARD_ROW2 route{};
            if(GetBestRoute2(nullptr,0,nullptr,&dest,0,&route,&source)==NO_ERROR){auto guid=network_interface_guid(route.InterfaceIndex);auto local=numeric(reinterpret_cast<const sockaddr*>(&source));if(guid.empty()||local.empty())return out;selected.insert(Json::array({family,guid,local,route.DestinationPrefix.PrefixLength}).dump());
                auto a=std::find_if(out.adapters.begin(),out.adapters.end(),[&](const auto& q){return q.index==route.InterfaceIndex||q.ipv6_index==route.InterfaceIndex;});if(a!=out.adapters.end())out.default_interfaces.push_back(std::string(family==AF_INET?"IPv4: ":"IPv6: ")+a->name+" · "+local);
            }
        }
        // A route-table inventory without a uniquely observed physical network profile is
        // not sufficient for a current proof. The passive adapter data remains displayable.
        if(out.profile_available&&physical_default_profile&&!rows.empty()&&!selected.empty()){Json j={{"all_routes",all_routes},{"defaults",rows},{"effective",selected},{"lan",Json::array()}};for(const auto& row:out.lan)j["lan"].push_back(row.digest);out.route_digest=digest(j.dump());}
        out.observed_ms=GetTickCount64();out.observed_when=utc_now();return out;
    }catch(...){out.route_digest.clear();out.lan.clear();out.gateway_routes.clear();out.gateway_inventory_complete=false;out.observed_ms=GetTickCount64();return out;}
}
}
