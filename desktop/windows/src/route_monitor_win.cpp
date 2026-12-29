#include <winsock2.h>
#include <ws2tcpip.h> // Required before iphlpapi.h for NETIOAPI interface declarations.
#include <windows.h>
#include <iphlpapi.h>
#include <objbase.h>
#include "contour/route_monitor_win.hpp"
#include "contour/platform.hpp"
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <map>
#include <set>
#include <limits>
#include <cstring>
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
namespace {
struct WsaScope{bool ready=false;WsaScope(){WSADATA d{};ready=WSAStartup(MAKEWORD(2,2),&d)==0;}~WsaScope(){if(ready)WSACleanup();}};
std::string route_numeric(const SOCKADDR* a){
    if(!a)return {};char text[INET6_ADDRSTRLEN]{};
    if(a->sa_family==AF_INET){auto v=reinterpret_cast<const sockaddr_in*>(a);if(!v->sin_addr.S_un.S_addr||!InetNtopA(AF_INET,&v->sin_addr,text,sizeof(text)))return {};return text;}
    if(a->sa_family==AF_INET6){auto v=reinterpret_cast<const sockaddr_in6*>(a);const IN6_ADDR zero{};if(std::memcmp(&v->sin6_addr,&zero,sizeof(zero))==0||!InetNtopA(AF_INET6,&v->sin6_addr,text,sizeof(text)))return {};return std::string(text)+(v->sin6_scope_id?"%"+std::to_string(v->sin6_scope_id):std::string{});}
    return {};
}
bool ordinary_link(unsigned type){return type==IF_TYPE_ETHERNET_CSMACD||type==IF_TYPE_IEEE80211||type==243||type==244;} // includes VM synthetic Ethernet, not generic VPN/PPP
struct EgressAdapter {bool eligible=false,has4=false,has6=false;std::string identity;};
struct EgressCandidate {std::uint64_t luid=0,metric=0;ADDRESS_FAMILY family=AF_UNSPEC;bool eligible=false;std::string identity;};
}
PhysicalRouteObservation read_physical_route_network(const std::string& owned_guid){
    PhysicalRouteObservation result;
    try{
        WsaScope wsa;if(!wsa.ready)return result;
        std::uint64_t owned=0;if(!owned_guid.empty()){if(!valid_guid(owned_guid))return result;GUID guid{};auto text=L"{"+std::wstring(owned_guid.begin(),owned_guid.end())+L"}";NET_LUID luid{};if(FAILED(CLSIDFromString(text.c_str(),&guid))||ConvertInterfaceGuidToLuid(&guid,&luid)!=NO_ERROR)return result;owned=luid.Value;}
        ULONG bytes=16384,rc=ERROR_BUFFER_OVERFLOW;std::vector<unsigned char> raw(bytes);
        for(unsigned i=0;i<4&&rc==ERROR_BUFFER_OVERFLOW;++i){rc=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_INCLUDE_GATEWAYS,nullptr,reinterpret_cast<PIP_ADAPTER_ADDRESSES>(raw.data()),&bytes);if(rc==ERROR_BUFFER_OVERFLOW){if(!bytes||bytes>4*1024*1024)return result;raw.resize(bytes);}}
        if(rc!=NO_ERROR)return result;
        std::map<std::uint64_t,EgressAdapter> adapters;
        for(auto* a=reinterpret_cast<PIP_ADAPTER_ADDRESSES>(raw.data());a;a=a->Next){
            if(a->Luid.Value==owned||a->OperStatus!=IfOperStatusUp)continue;
            EgressAdapter adapter;std::set<std::string> addresses,dns;
            for(auto* p=a->FirstUnicastAddress;p;p=p->Next){auto ip=route_numeric(p->Address.lpSockaddr);if(ip.empty()||p->DadState==IpDadStateTentative||p->DadState==IpDadStateDuplicate||p->DadState==IpDadStateInvalid)continue;
                auto sa=p->Address.lpSockaddr;if(sa->sa_family==AF_INET){adapter.has4=true;addresses.insert(ip+"/"+std::to_string(p->OnLinkPrefixLength));}
                else if(sa->sa_family==AF_INET6){auto v=reinterpret_cast<const sockaddr_in6*>(sa);if(IN6_IS_ADDR_LINKLOCAL(&v->sin6_addr))continue;adapter.has6=true;auto prefix=v->sin6_addr;auto* octets=reinterpret_cast<unsigned char*>(&prefix);unsigned bits=std::min<unsigned>(p->OnLinkPrefixLength,128);for(unsigned n=bits;n<128;++n)octets[n/8]&=static_cast<unsigned char>(~(1u<<(7-(n%8))));char network[INET6_ADDRSTRLEN]{};if(InetNtopA(AF_INET6,&prefix,network,sizeof(network)))addresses.insert(std::string(network)+"/"+std::to_string(bits));}
            }
            // IPv6 privacy-address rotation within the same on-link prefix is not an egress change.
            for(auto* p=a->FirstDnsServerAddress;p;p=p->Next){auto ip=route_numeric(p->Address.lpSockaddr);if(!ip.empty())dns.insert(ip);}
            adapter.eligible=ordinary_link(a->IfType)&&(adapter.has4||adapter.has6)&&!dns.empty();
            adapter.identity=std::to_string(a->Luid.Value)+"|";for(const auto& ip:addresses)adapter.identity+="a:"+ip+";";for(const auto& ip:dns)adapter.identity+="d:"+ip+";";
            adapters.emplace(a->Luid.Value,std::move(adapter));
        }
        PMIB_IPFORWARD_TABLE2 routes=nullptr;if(GetIpForwardTable2(AF_UNSPEC,&routes)!=NO_ERROR||!routes)return result;
        struct Free{PMIB_IPFORWARD_TABLE2 p;~Free(){FreeMibTable(p);}} free{routes};if(routes->NumEntries>65536)return result;
        std::vector<EgressCandidate> candidates;
        for(ULONG i=0;i<routes->NumEntries;++i){const auto& r=routes->Table[i];if(r.DestinationPrefix.PrefixLength||r.InterfaceLuid.Value==owned)continue;
            const auto family=r.DestinationPrefix.Prefix.si_family;if(family!=AF_INET&&family!=AF_INET6)continue;
            auto a=adapters.find(r.InterfaceLuid.Value);if(a==adapters.end()||(family==AF_INET&&!a->second.has4)||(family==AF_INET6&&!a->second.has6))continue;
            MIB_IPINTERFACE_ROW iface{};InitializeIpInterfaceEntry(&iface);iface.Family=family;iface.InterfaceLuid=r.InterfaceLuid;if(GetIpInterfaceEntry(&iface)!=NO_ERROR)continue;
            const auto hop=route_numeric(reinterpret_cast<const SOCKADDR*>(&r.NextHop));EgressCandidate c;c.luid=r.InterfaceLuid.Value;c.family=family;c.metric=static_cast<std::uint64_t>(r.Metric)+iface.Metric;c.eligible=a->second.eligible&&!hop.empty();c.identity=std::to_string(family)+"|"+a->second.identity+"gateway:"+hop;candidates.push_back(std::move(c));
        }
        std::set<std::string> identities;
        for(auto family:{AF_INET,AF_INET6}){
            std::uint64_t lowest=std::numeric_limits<std::uint64_t>::max();for(const auto& c:candidates)if(c.family==family)lowest=std::min(lowest,c.metric);
            for(const auto& c:candidates)if(c.family==family&&c.metric==lowest){if(c.eligible)identities.insert(c.identity);else result.other_route=true;}
            // A third-party split VPN can outrank a default using more-specific routes.
            // GetBestRoute2 is only a routing-table lookup to documentation prefixes; no packets.
            SOCKADDR_INET target{},source{};target.si_family=static_cast<ADDRESS_FAMILY>(family);
            if(family==AF_INET)InetPtonA(AF_INET,"203.0.113.9",&target.Ipv4.sin_addr);else InetPtonA(AF_INET6,"2001:db8::1234",&target.Ipv6.sin6_addr);
            MIB_IPFORWARD_ROW2 best{};if(GetBestRoute2(nullptr,0,nullptr,&target,0,&best,&source)==NO_ERROR&&best.InterfaceLuid.Value!=owned){auto a=adapters.find(best.InterfaceLuid.Value);if(a==adapters.end()||!a->second.eligible)result.other_route=true;}
        }
        for(const auto& identity:identities)result.identity+=identity+"\n";
        result.ready=!identities.empty()&&!result.other_route;return result;
    }catch(...){return {};}
}
SystemDnsBinding read_system_dns_binding(){
    WsaScope wsa;if(!wsa.ready)throw std::runtime_error("System DNS: Winsock unavailable");
    const auto observed=read_physical_route_network();if(!observed.ready||observed.other_route||observed.identity.empty())throw std::runtime_error("System DNS: ordinary physical egress is ambiguous or absent");
    PMIB_IPFORWARD_TABLE2 routes=nullptr;if(GetIpForwardTable2(AF_UNSPEC,&routes)!=NO_ERROR||!routes)throw std::runtime_error("System DNS: route inventory unavailable");
    struct Free{PMIB_IPFORWARD_TABLE2 p;~Free(){FreeMibTable(p);}} free{routes};if(routes->NumEntries>65536)throw std::runtime_error("System DNS: route inventory exceeds bound");
    NET_LUID selected{};std::set<ADDRESS_FAMILY> families;std::map<ADDRESS_FAMILY,std::string> physical_sources;
    for(auto family:{AF_INET,AF_INET6}){
        std::uint64_t lowest=std::numeric_limits<std::uint64_t>::max();std::set<std::uint64_t> best_luids;
        for(ULONG i=0;i<routes->NumEntries;++i){const auto& r=routes->Table[i];if(r.DestinationPrefix.PrefixLength||r.DestinationPrefix.Prefix.si_family!=family)continue;
            MIB_IF_ROW2 iface{};iface.InterfaceLuid=r.InterfaceLuid;if(GetIfEntry2(&iface)!=NO_ERROR||iface.OperStatus!=IfOperStatusUp)continue;
            MIB_IPINTERFACE_ROW row{};InitializeIpInterfaceEntry(&row);row.Family=static_cast<ADDRESS_FAMILY>(family);row.InterfaceLuid=r.InterfaceLuid;if(GetIpInterfaceEntry(&row)!=NO_ERROR)throw std::runtime_error("System DNS: default interface metric unavailable");
            auto metric=static_cast<std::uint64_t>(r.Metric)+row.Metric;if(metric<lowest){lowest=metric;best_luids.clear();}if(metric==lowest)best_luids.insert(r.InterfaceLuid.Value);
        }
        if(best_luids.empty())continue;if(best_luids.size()!=1)throw std::runtime_error("System DNS: equal-cost default adapters are ambiguous");
        NET_LUID candidate{};candidate.Value=*best_luids.begin();if(selected.Value&&selected.Value!=candidate.Value)throw std::runtime_error("System DNS: IPv4/IPv6 use different default adapters");
        SOCKADDR_INET target{},source{};target.si_family=static_cast<ADDRESS_FAMILY>(family);if(family==AF_INET)InetPtonA(AF_INET,"203.0.113.9",&target.Ipv4.sin_addr);else InetPtonA(AF_INET6,"2001:db8::1234",&target.Ipv6.sin6_addr);
        MIB_IPFORWARD_ROW2 route{};if(GetBestRoute2(nullptr,0,nullptr,&target,0,&route,&source)!=NO_ERROR||route.InterfaceLuid.Value!=candidate.Value||route_numeric(reinterpret_cast<const SOCKADDR*>(&source)).empty())throw std::runtime_error("System DNS: effective route or source differs from default");
        MIB_IPINTERFACE_ROW row{};InitializeIpInterfaceEntry(&row);row.Family=static_cast<ADDRESS_FAMILY>(family);row.InterfaceLuid=candidate;
        if(GetIpInterfaceEntry(&row)!=NO_ERROR||row.ForwardingEnabled)throw std::runtime_error("System DNS: forwarding on the selected physical adapter prevents safe TUN egress; routes unchanged");
        selected=candidate;families.insert(static_cast<ADDRESS_FAMILY>(family));physical_sources.emplace(static_cast<ADDRESS_FAMILY>(family),route_numeric(reinterpret_cast<const SOCKADDR*>(&source)));
    }
    if(!selected.Value||families.empty())throw std::runtime_error("System DNS: selected direct interface unavailable");
    MIB_IF_ROW2 iface{};iface.InterfaceLuid=selected;if(GetIfEntry2(&iface)!=NO_ERROR||iface.OperStatus!=IfOperStatusUp||!ordinary_link(iface.Type)||iface.TunnelType!=TUNNEL_TYPE_NONE)throw std::runtime_error("System DNS: selected interface is not an ordinary Ethernet/Wi-Fi adapter");
    wchar_t alias[IF_MAX_STRING_SIZE+1]{};if(ConvertInterfaceLuidToAlias(&selected,alias,IF_MAX_STRING_SIZE+1)!=NO_ERROR||!alias[0])throw std::runtime_error("System DNS: exact interface alias unavailable");
    ULONG bytes=16384,rc=ERROR_BUFFER_OVERFLOW;std::vector<unsigned char> raw(bytes);for(unsigned i=0;i<4&&rc==ERROR_BUFFER_OVERFLOW;++i){rc=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_INCLUDE_GATEWAYS,nullptr,reinterpret_cast<PIP_ADAPTER_ADDRESSES>(raw.data()),&bytes);if(rc==ERROR_BUFFER_OVERFLOW){if(!bytes||bytes>4*1024*1024)throw std::runtime_error("System DNS: adapter inventory too large");raw.resize(bytes);}}
    if(rc!=NO_ERROR)throw std::runtime_error("System DNS: adapter inventory unavailable");
    PIP_ADAPTER_ADDRESSES selected_adapter=nullptr;for(auto* a=reinterpret_cast<PIP_ADAPTER_ADDRESSES>(raw.data());a;a=a->Next)if(a->Luid.Value==selected.Value){if(selected_adapter)throw std::runtime_error("System DNS: duplicate adapter identity");selected_adapter=a;}
    if(!selected_adapter||selected_adapter->OperStatus!=IfOperStatusUp)throw std::runtime_error("System DNS: configured interface disappeared");
    std::set<std::string> assigned;for(auto* u=selected_adapter->FirstUnicastAddress;u;u=u->Next)if(u->DadState==IpDadStatePreferred||u->DadState==IpDadStateDeprecated){auto address=route_numeric(u->Address.lpSockaddr);if(!address.empty())assigned.insert(std::move(address));}
    for(const auto& [family,source]:physical_sources)if(!assigned.contains(source))throw std::runtime_error("System DNS: effective source is not assigned to selected adapter");
    SystemDnsBinding binding{utf8(alias),observed.identity,{}};std::set<std::string> unique;
    for(auto* p=selected_adapter->FirstDnsServerAddress;p;p=p->Next){
        auto* sa=p->Address.lpSockaddr;if(!sa)throw std::runtime_error("System DNS: invalid configured resolver");
        auto peer=route_numeric(sa);if(peer.empty())throw std::runtime_error("System DNS: invalid configured resolver address");
        SOCKADDR_INET destination{};destination.si_family=sa->sa_family;
        if(sa->sa_family==AF_INET){auto v=reinterpret_cast<sockaddr_in*>(sa);const auto ip=ntohl(v->sin_addr.S_un.S_addr);if((ip>>24)==127||(ip>>24)>=224||(ip>>24)==0)throw std::runtime_error("System DNS: local-loopback or invalid configured resolver cannot be used safely");destination.Ipv4=*v;}
        else if(sa->sa_family==AF_INET6){auto v=reinterpret_cast<sockaddr_in6*>(sa);if(IN6_IS_ADDR_LOOPBACK(&v->sin6_addr)||IN6_IS_ADDR_LINKLOCAL(&v->sin6_addr)||IN6_IS_ADDR_MULTICAST(&v->sin6_addr)||v->sin6_scope_id||IN6_IS_ADDR_V4MAPPED(&v->sin6_addr))throw std::runtime_error("System DNS: scoped/link-local IPv6 resolver is not supported by this explicit TUN DNS path");destination.Ipv6=*v;}
        else throw std::runtime_error("System DNS: configured resolver family not supported");
        if(!families.contains(sa->sa_family))throw std::runtime_error("System DNS: configured resolver has no matching ordinary default path");
        SOCKADDR_INET source{};MIB_IPFORWARD_ROW2 route{};if(GetBestRoute2(nullptr,0,nullptr,&destination,0,&route,&source)!=NO_ERROR||route.InterfaceLuid.Value!=selected.Value||!assigned.contains(route_numeric(reinterpret_cast<const SOCKADDR*>(&source))))throw std::runtime_error("System DNS: resolver route/source is not the selected physical adapter");
        if(unique.insert(peer).second){if(binding.peers.size()>=8)throw std::runtime_error("System DNS: configured resolver count exceeds limit");binding.peers.push_back(std::move(peer));}
    }
    if(binding.peers.empty())throw std::runtime_error("System DNS: no configured numeric resolver on selected interface");
    const auto after=read_physical_route_network();if(!after.ready||after.other_route||after.identity!=binding.physical_identity)throw std::runtime_error("System DNS: physical egress changed during preflight");
    return binding;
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
