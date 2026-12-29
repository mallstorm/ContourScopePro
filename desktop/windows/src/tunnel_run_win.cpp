#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <tlhelp32.h>
#include <iphlpapi.h>
#include <fwpmu.h>
#include <wintrust.h>
#include <softpub.h>
#include <objbase.h>
#include <bcrypt.h>
#include <curl/curl.h>
#include <mutex>
#include "contour/tunnel_run_win.hpp"
#include "contour/route_monitor_win.hpp"
#include "contour/gateway_win.hpp"
#include "contour/dns_health.hpp"
#include "contour/subscription.hpp"
#include "contour/profile_scan_win.hpp"
#include "contour/process_routes_win.hpp"
#include "contour/platform.hpp"
#include "native_integrity_win.hpp"
#include "native_os_win.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <iterator>
#include <future>
#include <map>
#include <chrono>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
struct Handle {HANDLE h=nullptr;~Handle(){close();}void close(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}};
struct SecureStringWipe {std::string& value;~SecureStringWipe(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}};
struct Mib {void* p=nullptr;~Mib(){if(p)FreeMibTable(p);}};
struct Wfp {HANDLE h=nullptr;~Wfp(){if(h)FwpmEngineClose0(h);}};
struct WfpMemory {void* p=nullptr;~WfpMemory(){if(p)FwpmFreeMemory0(&p);}};
struct WfpEnum {HANDLE engine=nullptr,h=nullptr;bool filter=false;~WfpEnum(){if(h){if(filter)FwpmFilterDestroyEnumHandle0(engine,h);else FwpmSubLayerDestroyEnumHandle0(engine,h);}}};
struct Attributes {
    LPPROC_THREAD_ATTRIBUTE_LIST p=nullptr;
    Attributes(){SIZE_T n=0;InitializeProcThreadAttributeList(nullptr,1,0,&n);p=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(),0,n));if(!p)throw std::runtime_error("TUN process attribute allocation");if(!InitializeProcThreadAttributeList(p,1,0,&n)){HeapFree(GetProcessHeap(),0,p);p=nullptr;throw std::runtime_error("TUN process attributes");}}
    ~Attributes(){if(p){DeleteProcThreadAttributeList(p);HeapFree(GetProcessHeap(),0,p);}}
};
struct Winsock {Winsock(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock unavailable");}~Winsock(){WSACleanup();}};
struct Prefix {
    SOCKADDR_INET address{};unsigned length=0;
    static Prefix parse(const std::string& value){
        auto slash=value.find('/');if(slash==std::string::npos||slash==0||slash+1>=value.size())throw std::runtime_error("Invalid TUN prefix");
        std::string ip=value.substr(0,slash),bits=value.substr(slash+1);if(bits.size()>3||!std::all_of(bits.begin(),bits.end(),[](unsigned char c){return c>='0'&&c<='9';}))throw std::runtime_error("Invalid TUN prefix length");
        Prefix p;p.length=static_cast<unsigned>(std::stoi(bits));
        p.address.Ipv4.sin_family=AF_INET;
        if(InetPtonA(AF_INET,ip.c_str(),&p.address.Ipv4.sin_addr)==1){if(p.length>32)throw std::runtime_error("IPv4 prefix length");}
        else{p.address={};p.address.Ipv6.sin6_family=AF_INET6;if(InetPtonA(AF_INET6,ip.c_str(),&p.address.Ipv6.sin6_addr)!=1||p.length>128)throw std::runtime_error("IPv6 prefix");}
        return p;
    }
};
bool equal_addr(const SOCKADDR_INET& a,const SOCKADDR_INET& b){
    if(a.si_family!=b.si_family)return false;
    if(a.si_family==AF_INET)return a.Ipv4.sin_addr.S_un.S_addr==b.Ipv4.sin_addr.S_un.S_addr;
    if(a.si_family==AF_INET6)return std::memcmp(&a.Ipv6.sin6_addr,&b.Ipv6.sin6_addr,sizeof(IN6_ADDR))==0;
    return false;
}
std::string key_addr(const SOCKADDR_INET& a){
    char buffer[INET6_ADDRSTRLEN]{};
    if(a.si_family==AF_INET){if(!InetNtopA(AF_INET,const_cast<IN_ADDR*>(&a.Ipv4.sin_addr),buffer,sizeof(buffer)))throw std::runtime_error("IPv4 format");}
    else if(a.si_family==AF_INET6){if(!InetNtopA(AF_INET6,const_cast<IN6_ADDR*>(&a.Ipv6.sin6_addr),buffer,sizeof(buffer)))throw std::runtime_error("IPv6 format");}
    else return "?";
    return buffer;
}
std::vector<std::string> default_routes(){
    PMIB_IPFORWARD_TABLE2 table=nullptr;if(GetIpForwardTable2(AF_UNSPEC,&table)!=NO_ERROR)throw std::runtime_error("Cannot read default routes");
    Mib memory{table};std::vector<std::string> keys;
    for(ULONG i=0;i<table->NumEntries;++i){const auto& r=table->Table[i];if(r.DestinationPrefix.PrefixLength==0)keys.push_back(std::to_string(r.InterfaceLuid.Value)+"|"+key_addr(r.DestinationPrefix.Prefix)+"|"+key_addr(r.NextHop)+"|"+std::to_string(r.Metric));}
    std::sort(keys.begin(),keys.end());return keys;
}
GUID parse_guid(const std::string& text){
    if(text.size()!=36)throw std::runtime_error("Invalid tunnel GUID");
    auto w=L"{"+std::wstring(text.begin(),text.end())+L"}";GUID guid{};
    if(FAILED(CLSIDFromString(w.c_str(),&guid)))throw std::runtime_error("Invalid tunnel GUID");return guid;
}
std::wstring guid_key(const GUID& g){wchar_t value[40]{};StringFromGUID2(g,value,40);return value;}
std::set<std::wstring> xray_sublayers(){
    Wfp e;if(FwpmEngineOpen0(nullptr,RPC_C_AUTHN_WINNT,nullptr,nullptr,&e.h)!=ERROR_SUCCESS)throw std::runtime_error("Cannot inspect WFP");
    WfpEnum iter{e.h,nullptr,false};if(FwpmSubLayerCreateEnumHandle0(e.h,nullptr,&iter.h)!=ERROR_SUCCESS)throw std::runtime_error("WFP sublayer enumeration");
    std::set<std::wstring> result;
    for(unsigned page=0;page<100;++page){
        FWPM_SUBLAYER0** rows=nullptr;UINT32 n=0;auto code=FwpmSubLayerEnum0(e.h,iter.h,128,&rows,&n);WfpMemory memory{rows};
        if(code!=ERROR_SUCCESS)throw std::runtime_error("WFP sublayer enumeration");if(!n)return result;
        for(UINT32 j=0;j<n;++j)if(rows[j]->displayData.name&&std::wstring(rows[j]->displayData.name)==L"Xray TUN")result.insert(guid_key(rows[j]->subLayerKey));
    }
    throw std::runtime_error("WFP enumeration limit");
}
std::vector<std::string> dns_inventory(){
    std::vector<std::string> values;for(const auto& a:local_adapters())if(a.up&&a.index&&a.type!=IF_TYPE_SOFTWARE_LOOPBACK)values.push_back(std::to_string(a.index)+"|"+std::to_string(a.type)+"|"+a.dns);std::sort(values.begin(),values.end());return values;
}
std::string recovery_digest(const Json& value){
    const auto bytes=value.dump();BCRYPT_ALG_HANDLE algorithm{};BCRYPT_HASH_HANDLE hash{};DWORD object_size=0,returned=0;std::array<unsigned char,32> digest{};
    bool ok=false;if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptGetProperty(algorithm,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&object_size),sizeof(object_size),&returned,0)>=0&&object_size<=1024*1024){
        std::vector<unsigned char> object(object_size);if(BCryptCreateHash(algorithm,&hash,object.data(),object_size,nullptr,0,0)>=0){ok=bytes.size()<=0xffffffffu&&BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),static_cast<ULONG>(bytes.size()),0)>=0&&BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;BCryptDestroyHash(hash);hash=nullptr;}
    }if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);if(!ok)throw std::runtime_error("Recovery baseline digest unavailable");std::string out;for(auto x:digest){out+="0123456789abcdef"[x>>4];out+="0123456789abcdef"[x&15];}return out;
}
std::string guard_digest(const std::set<std::wstring>& guards){Json list=Json::array();for(const auto& g:guards)list.push_back(utf8(g));return recovery_digest(list);}
std::optional<bool> adapter_absent(const GUID& guid){PMIB_IF_TABLE2 table=nullptr;if(GetIfTable2(&table)!=NO_ERROR||!table)return {};Mib memory{table};for(ULONG i=0;i<table->NumEntries;++i)if(InlineIsEqualGUID(table->Table[i].InterfaceGuid,guid))return false;return true;}
std::uint64_t creation_time(HANDLE process){FILETIME c{},e{},k{},u{};if(!GetProcessTimes(process,&c,&e,&k,&u))return 0;return (static_cast<std::uint64_t>(c.dwHighDateTime)<<32)|c.dwLowDateTime;}
std::optional<bool> recorded_host_absent(DWORD pid,std::uint64_t created){Handle process;process.h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);if(!process.h){return GetLastError()==ERROR_INVALID_PARAMETER?std::optional<bool>(true):std::nullopt;}if(WaitForSingleObject(process.h,0)==WAIT_OBJECT_0)return true;auto actual=creation_time(process.h);if(!actual)return {};return actual!=created;}
std::optional<bool> recorded_route_children_absent(DWORD parent,std::uint64_t created){
    Handle snapshot;snapshot.h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot.h==INVALID_HANDLE_VALUE)return {};
    PROCESSENTRY32W row{sizeof(row)};if(!Process32FirstW(snapshot.h,&row))return {};
    do{
        if(row.th32ParentProcessID!=parent||(_wcsicmp(row.szExeFile,L"xray.exe")&&_wcsicmp(row.szExeFile,L"sing-box.exe")))continue;
        Handle child;child.h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,row.th32ProcessID);
        if(!child.h){if(GetLastError()==ERROR_INVALID_PARAMETER)continue;return {};}
        const auto state=WaitForSingleObject(child.h,0);if(state==WAIT_OBJECT_0)continue;if(state!=WAIT_TIMEOUT)return {};
        const auto birth=creation_time(child.h);if(!birth)return {};if(birth>=created)return false;
    }while(Process32NextW(snapshot.h,&row));
    if(GetLastError()!=ERROR_NO_MORE_FILES)return {};return true;
}
bool checked_true(const Json& checks,const char* key){auto it=checks.find(key);return it!=checks.end()&&it->is_boolean()&&it->get<bool>();}
Json restoration_checks(const GUID& guid,const std::string& routes,const std::string& dns,const std::string& wfp){
    Json result={{"adapter_absent",nullptr},{"routes_match",nullptr},{"dns_match",nullptr},{"wfp_match",nullptr}};
    try{if(auto absent=adapter_absent(guid))result["adapter_absent"]=*absent;}catch(...){}
    try{result["routes_match"]=recovery_digest(default_routes())==routes;}catch(...){}
    try{result["dns_match"]=recovery_digest(dns_inventory())==dns;}catch(...){}
    try{result["wfp_match"]=guard_digest(xray_sublayers())==wfp;}catch(...){}
    result["restored"]=checked_true(result,"adapter_absent")&&checked_true(result,"routes_match")&&checked_true(result,"dns_match")&&checked_true(result,"wfp_match");return result;
}
bool owned_guard(const std::set<std::wstring>& before,NET_LUID luid){
    auto after=xray_sublayers();std::vector<std::wstring> added;
    std::set_difference(after.begin(),after.end(),before.begin(),before.end(),std::back_inserter(added));
    if(added.size()!=1)return false;
    GUID key{};if(FAILED(CLSIDFromString(added.front().c_str(),&key)))return false;
    Wfp e;if(FwpmEngineOpen0(nullptr,RPC_C_AUTHN_WINNT,nullptr,nullptr,&e.h)!=ERROR_SUCCESS)return false;
    WfpEnum iter{e.h,nullptr,true};if(FwpmFilterCreateEnumHandle0(e.h,nullptr,&iter.h)!=ERROR_SUCCESS)return false;
    unsigned n_owned=0;bool matched=false;
    for(unsigned page=0;page<500;++page){
        FWPM_FILTER0** rows=nullptr;UINT32 n=0;auto code=FwpmFilterEnum0(e.h,iter.h,128,&rows,&n);WfpMemory memory{rows};
        if(code!=ERROR_SUCCESS)return false;if(!n)return n_owned>=4&&matched;
        for(UINT32 j=0;j<n;++j){auto* f=rows[j];if(!IsEqualGUID(f->subLayerKey,key))continue;++n_owned;
            for(UINT32 k=0;k<f->numFilterConditions;++k){const auto& c=f->filterCondition[k];if(c.conditionValue.type==FWP_UINT64&&c.conditionValue.uint64&&*c.conditionValue.uint64==luid.Value)matched=true;}
        }
    }return false;
}
bool elevated(){HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;Handle h{token};TOKEN_ELEVATION value{};DWORD bytes=0;return GetTokenInformation(token,TokenElevation,&value,sizeof(value),&bytes)&&value.TokenIsElevated;}
bool signed_wintun(const std::filesystem::path& file){
    WINTRUST_FILE_INFO info{};info.cbStruct=sizeof(info);info.pcwszFilePath=file.c_str();
    WINTRUST_DATA data{};data.cbStruct=sizeof(data);data.dwUIChoice=WTD_UI_NONE;data.fdwRevocationChecks=WTD_REVOKE_NONE;data.dwUnionChoice=WTD_CHOICE_FILE;data.pFile=&info;data.dwStateAction=WTD_STATEACTION_VERIFY;data.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;auto result=WinVerifyTrust(nullptr,&policy,&data);
    data.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(nullptr,&policy,&data);return result==ERROR_SUCCESS;
}
bool route_exists(NET_LUID luid,const Prefix& p){
    PMIB_IPFORWARD_TABLE2 table=nullptr;if(GetIpForwardTable2(p.address.si_family,&table)!=NO_ERROR)return false;Mib memory{table};
    for(ULONG i=0;i<table->NumEntries;++i){const auto& r=table->Table[i];if(r.InterfaceLuid.Value==luid.Value&&r.DestinationPrefix.PrefixLength==p.length&&equal_addr(r.DestinationPrefix.Prefix,p.address))return true;}return false;
}
bool address_exists(NET_LUID luid,const Prefix& p){
    PMIB_UNICASTIPADDRESS_TABLE table=nullptr;if(GetUnicastIpAddressTable(p.address.si_family,&table)!=NO_ERROR)return false;Mib memory{table};
    for(ULONG i=0;i<table->NumEntries;++i){const auto& r=table->Table[i];if(r.InterfaceLuid.Value==luid.Value&&r.OnLinkPrefixLength==p.length&&equal_addr(r.Address,p.address)&&r.DadState==IpDadStatePreferred)return true;}return false;
}
bool dns_present(NET_LUID luid,const Prefix& ip4,const Prefix& ip6){
    ULONG size=16384;std::vector<unsigned char> buffer(size);auto* first=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    auto code=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,first,&size);if(code==ERROR_BUFFER_OVERFLOW&&size<=2*1024*1024){buffer.resize(size);first=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());code=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,first,&size);}
    if(code!=NO_ERROR)return false;
    for(auto* a=first;a;a=a->Next)if(a->Luid.Value==luid.Value){
        bool v4=false,v6=false;
        for(auto* d=a->FirstDnsServerAddress;d;d=d->Next){SOCKADDR_INET ip{};if(!d->Address.lpSockaddr)continue;
            if(d->Address.lpSockaddr->sa_family==AF_INET&&d->Address.iSockaddrLength>=sizeof(sockaddr_in))ip.Ipv4=*reinterpret_cast<sockaddr_in*>(d->Address.lpSockaddr);
            else if(d->Address.lpSockaddr->sa_family==AF_INET6&&d->Address.iSockaddrLength>=sizeof(sockaddr_in6))ip.Ipv6=*reinterpret_cast<sockaddr_in6*>(d->Address.lpSockaddr);else continue;
            if(equal_addr(ip,ip4.address))v4=true;else if(equal_addr(ip,ip6.address))v6=true;else return false;
        }return v4&&v6;
    }return false;
}
bool best_route(NET_LUID luid,const Prefix& target){
    MIB_IPFORWARD_ROW2 route{};SOCKADDR_INET source{};return GetBestRoute2(nullptr,0,nullptr,&target.address,0,&route,&source)==NO_ERROR&&route.InterfaceLuid.Value==luid.Value;
}
}
Json capture_route_recovery_baseline(const std::string& guid){
    Winsock w;const auto identity=parse_guid(guid);auto absent=adapter_absent(identity);if(!absent||!*absent)throw std::runtime_error("Recovery adapter identity not absent before launch");auto created=creation_time(GetCurrentProcess());if(!created)throw std::runtime_error("Recovery host identity unavailable");
    return Json{{"version",1},{"guid",guid},{"routes",recovery_digest(default_routes())},{"dns",recovery_digest(dns_inventory())},{"wfp",guard_digest(xray_sublayers())},{"host_pid",GetCurrentProcessId()},{"host_created",created}};
}
bool valid_route_recovery_baseline(const Json& receipt) noexcept{try{if(!receipt.is_object()||receipt.size()!=7||receipt.value("version",0)!=1||!receipt.contains("guid")||!receipt.at("guid").is_string())return false;(void)parse_guid(receipt.at("guid").get<std::string>());for(const char* key:{"routes","dns","wfp"}){auto value=receipt.value(key,"");if(value.size()!=64||!std::all_of(value.begin(),value.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))return false;}return receipt.at("host_pid").is_number_unsigned()&&receipt.at("host_pid").get<std::uint64_t>()>0&&receipt.at("host_pid").get<std::uint64_t>()<=MAXDWORD&&receipt.at("host_created").is_number_unsigned()&&receipt.at("host_created").get<std::uint64_t>()>0;}catch(...){return false;}}
Json route_restart_checkpoint(){
    FILETIME now{};GetSystemTimeAsFileTime(&now);const auto wall=(static_cast<std::uint64_t>(now.dwHighDateTime)<<32)|now.dwLowDateTime;const auto uptime=GetTickCount64();
    return Json{{"uptime_ms",uptime},{"observed_100ns",wall},{"boot_estimate_100ns",wall>=uptime*10000ULL?wall-uptime*10000ULL:0ULL}};
}
bool route_restart_observed(const Json& before,const Json& after) noexcept{
    try{const auto old_u=before.at("uptime_ms").get<std::uint64_t>(),new_u=after.at("uptime_ms").get<std::uint64_t>(),old_seen=before.at("observed_100ns").get<std::uint64_t>(),new_seen=after.at("observed_100ns").get<std::uint64_t>(),old_boot=before.at("boot_estimate_100ns").get<std::uint64_t>(),new_boot=after.at("boot_estimate_100ns").get<std::uint64_t>();
        if(!old_u||!old_boot||!new_boot||old_u>UINT64_MAX/10000ULL||new_u>UINT64_MAX/10000ULL)return false;
        if(old_seen<old_boot||new_seen<new_boot||old_seen-old_boot!=old_u*10000ULL||new_seen-new_boot!=new_u*10000ULL)return false;
        return new_u<old_u&&new_seen>old_seen&&new_boot>=old_seen&&new_boot-old_boot>=30000000ULL;
    }catch(...){return false;}
}
namespace {
void legacy_process_observations(Json& result){try{Handle snapshot;snapshot.h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot.h!=INVALID_HANDLE_VALUE){PROCESSENTRY32W process{};process.dwSize=sizeof(process);if(Process32FirstW(snapshot.h,&process)){unsigned hosts=0,cores=0;do{if(process.th32ProcessID!=GetCurrentProcessId()&&_wcsicmp(process.szExeFile,L"ContourRouteHost.exe")==0)++hosts;if(_wcsicmp(process.szExeFile,L"xray.exe")==0)++cores;}while(Process32NextW(snapshot.h,&process));if(GetLastError()==ERROR_NO_MORE_FILES){result["other_named_route_hosts"]=hosts;result["named_xray_processes"]=cores;}}}}catch(...){}}
void legacy_current_observations(Json& result){
    // Conservative read-only observations, including ambiguous names.
    result["legacy_elevated"]=elevated();result["boot"]=route_restart_checkpoint();
    unsigned adapters=0,ambiguous_wintun=0,peer_routes=0,peer_addresses=0,peer_dns=0;
    PMIB_IF_TABLE2 interfaces=nullptr;if(GetIfTable2(&interfaces)!=NO_ERROR||!interfaces)throw std::runtime_error("Cannot inspect legacy interfaces");Mib interface_memory{interfaces};
    for(ULONG i=0;i<interfaces->NumEntries;++i){const auto& row=interfaces->Table[i];std::wstring alias=row.Alias,description=row.Description;const bool contour=alias.starts_with(L"Contour-")||alias.starts_with(L"Contour ")||alias.starts_with(L"ContourLab")||description.find(L"Contour Scope Pro")!=std::wstring::npos;if(contour)++adapters;else if(row.OperStatus==IfOperStatusUp&&(description.find(L"Wintun")!=std::wstring::npos||description.find(L"WireGuard Tunnel")!=std::wstring::npos))++ambiguous_wintun;}
    result["contour_named_adapters"]=adapters;result["legacy_ambiguous_wintun"]=ambiguous_wintun;
    const auto peer4=Prefix::parse("198.18.0.2/32"),peer6=Prefix::parse("fd89:434f:4e54::2/128"),local4=Prefix::parse("198.18.0.1/32"),local6=Prefix::parse("fd89:434f:4e54::1/128");
    auto owned_address=[&](const SOCKADDR_INET& a){return equal_addr(a,peer4.address)||equal_addr(a,peer6.address)||equal_addr(a,local4.address)||equal_addr(a,local6.address);};
    PMIB_IPFORWARD_TABLE2 routes=nullptr;if(GetIpForwardTable2(AF_UNSPEC,&routes)!=NO_ERROR||!routes)throw std::runtime_error("Cannot inspect legacy routes");Mib route_memory{routes};
    const auto network4=Prefix::parse("198.18.0.0/30"),network6=Prefix::parse("fd89:434f:4e54::/126");
    for(ULONG i=0;i<routes->NumEntries;++i){const auto& r=routes->Table[i];auto dest=r.DestinationPrefix.Prefix;const auto bits=r.DestinationPrefix.PrefixLength;
        if(owned_address(r.NextHop)||owned_address(dest)||(bits==30&&equal_addr(dest,network4.address))||(bits==126&&equal_addr(dest,network6.address)))++peer_routes;}
    result["legacy_peer_routes"]=peer_routes;
    PMIB_UNICASTIPADDRESS_TABLE addresses=nullptr;if(GetUnicastIpAddressTable(AF_UNSPEC,&addresses)!=NO_ERROR||!addresses)throw std::runtime_error("Cannot inspect legacy addresses");Mib address_memory{addresses};
    for(ULONG i=0;i<addresses->NumEntries;++i)if(owned_address(addresses->Table[i].Address))++peer_addresses;result["legacy_peer_addresses"]=peer_addresses;
    auto dns=dns_inventory();for(const auto& item:dns)if(item.find("198.18.0.2")!=std::string::npos||item.find("fd89:434f:4e54::2")!=std::string::npos)++peer_dns;result["legacy_peer_dns"]=peer_dns;result["dns_interface_count"]=dns.size();
    auto defaults=default_routes();result["default_route_count"]=defaults.size();auto guards=xray_sublayers();result["xray_guard_count"]=guards.size();
    auto target=Prefix::parse("203.0.113.9/32");MIB_IPFORWARD_ROW2 egress{};SOCKADDR_INET source{};bool egress_ok=false;unsigned index=0;
    if(GetBestRoute2(nullptr,0,nullptr,&target.address,0,&egress,&source)==NO_ERROR&&egress.DestinationPrefix.PrefixLength==0&&egress.NextHop.si_family==AF_INET&&egress.NextHop.Ipv4.sin_addr.S_un.S_addr!=0&&source.si_family==AF_INET&&source.Ipv4.sin_addr.S_un.S_addr!=0&&!owned_address(egress.NextHop)&&!owned_address(source)){
        MIB_IF_ROW2 row{};row.InterfaceLuid=egress.InterfaceLuid;if(GetIfEntry2(&row)==NO_ERROR&&row.OperStatus==IfOperStatusUp&&row.InterfaceAndOperStatusFlags.HardwareInterface&&(row.Type==IF_TYPE_ETHERNET_CSMACD||row.Type==IF_TYPE_IEEE80211)){
            index=egress.InterfaceIndex;for(const auto& a:local_adapters())if(a.index==index&&a.up&&!a.gateway.empty()&&!a.addresses.empty()&&!a.dns.empty()&&a.dns.find("198.18.0.2")==std::string::npos&&a.dns.find("fd89:434f:4e54::2")==std::string::npos){std::istringstream list(a.dns);std::string value;bool valid=true,any=false;while(list>>value){if(auto zone=value.find('%');zone!=std::string::npos)value.resize(zone);IN_ADDR ip4{};IN6_ADDR ip6{};const auto w=wide(value);if(InetPtonW(AF_INET,w.c_str(),&ip4)==1){valid=valid&&ip4.S_un.S_addr!=0;any=true;}else if(InetPtonW(AF_INET6,w.c_str(),&ip6)==1){const IN6_ADDR zero{};valid=valid&&std::memcmp(&ip6,&zero,sizeof(ip6))!=0;any=true;}else valid=false;}if(!valid||!any)continue;egress_ok=true;result["legacy_egress_name"]=a.name.substr(0,180);result["legacy_egress_dns"]=a.dns.substr(0,320);break;}
        }
    }
    result["legacy_egress_valid"]=egress_ok;result["legacy_egress_index"]=index;result["legacy_current_digest"]=recovery_digest(Json{{"routes",defaults},{"dns",dns},{"wfp",guard_digest(guards)},{"index",index}});
}
}
Json assess_route_recovery(const Json& receipt,bool ordinary,std::stop_token stop){
    Json result={{"baseline_valid",false},{"host_absent",nullptr},{"route_children_absent",nullptr},{"adapter_absent",nullptr},{"routes_match",nullptr},{"dns_match",nullptr},{"wfp_match",nullptr},{"ordinary_https",nullptr},{"confirmed",false}};
    if(!valid_route_recovery_baseline(receipt)){// Legacy preview: report current observations only, never clear without an exact saved baseline.
        legacy_process_observations(result);
        try{Winsock w;legacy_current_observations(result);if(ordinary&&!stop.stop_requested()){auto controls=probe_route_connectivity(7,stop);result["ordinary_https"]=!stop.stop_requested()&&route_connectivity_healthy(controls);result["ordinary_codes"]=controls.code;Json after;legacy_process_observations(after);legacy_current_observations(after);bool stable=true;for(const char* key:{"other_named_route_hosts","named_xray_processes","contour_named_adapters","legacy_ambiguous_wintun","legacy_peer_routes","legacy_peer_addresses","legacy_peer_dns","xray_guard_count","legacy_egress_valid","legacy_current_digest"})if(!result.contains(key)||!after.contains(key)||result[key]!=after[key])stable=false;result["legacy_state_stable"]=stable;if(stable)result["boot"]=after.at("boot");}}catch(...){}
        auto zero=[&](const char* name){auto i=result.find(name);return i!=result.end()&&i->is_number_unsigned()&&i->get<std::uint64_t>()==0;};
        result["legacy_current_clean"]=checked_true(result,"legacy_state_stable")&&checked_true(result,"legacy_elevated")&&zero("other_named_route_hosts")&&zero("named_xray_processes")&&zero("contour_named_adapters")&&zero("legacy_ambiguous_wintun")&&zero("legacy_peer_routes")&&zero("legacy_peer_addresses")&&zero("legacy_peer_dns")&&zero("xray_guard_count")&&checked_true(result,"legacy_egress_valid")&&checked_true(result,"ordinary_https")&&result.contains("legacy_current_digest");
        return result;}result["baseline_valid"]=true;
    try{Winsock w;auto host=recorded_host_absent(receipt.at("host_pid").get<DWORD>(),receipt.at("host_created").get<std::uint64_t>());if(host)result["host_absent"]=*host;auto children=recorded_route_children_absent(receipt.at("host_pid").get<DWORD>(),receipt.at("host_created").get<std::uint64_t>());if(children)result["route_children_absent"]=*children;auto checks=restoration_checks(parse_guid(receipt.at("guid").get<std::string>()),receipt.at("routes").get<std::string>(),receipt.at("dns").get<std::string>(),receipt.at("wfp").get<std::string>());for(const char* key:{"adapter_absent","routes_match","dns_match","wfp_match"})result[key]=checks.at(key);if(ordinary&&checked_true(result,"host_absent")&&checked_true(result,"route_children_absent")&&checked_true(checks,"restored")&&!stop.stop_requested()){auto controls=probe_route_connectivity(7,stop);result["ordinary_https"]=!stop.stop_requested()&&route_connectivity_healthy(controls);result["ordinary_codes"]=controls.code;auto after_children=recorded_route_children_absent(receipt.at("host_pid").get<DWORD>(),receipt.at("host_created").get<std::uint64_t>());result["route_children_absent"]=after_children?Json(*after_children):Json(nullptr);}
        result["confirmed"]=checked_true(result,"host_absent")&&checked_true(result,"route_children_absent")&&checked_true(checks,"restored")&&(!ordinary||checked_true(result,"ordinary_https"));
    }catch(...){}return result;
}

namespace {
void wipe_metrics_config(Json& cfg)noexcept{
    try{if(!cfg.is_object()||!cfg.contains("inbounds")||!cfg["inbounds"].is_array())return;for(auto& inbound:cfg["inbounds"])if(inbound.is_object()&&inbound.value("tag","")=="contour-private-metrics-in"){
        auto& pass=inbound.at("settings").at("accounts").at(0).at("pass").get_ref<std::string&>();if(!pass.empty())SecureZeroMemory(pass.data(),pass.size());pass.clear();
    }}catch(...){}
}
struct MetricsConfigWipe{Json& value;~MetricsConfigWipe(){wipe_metrics_config(value);}};
struct RouteMetricsBinding {
    unsigned short port=0;std::string password;std::vector<RouteTrafficGroup> groups;
    RouteMetricsBinding()=default;RouteMetricsBinding(RouteMetricsBinding&&)=default;RouteMetricsBinding& operator=(RouteMetricsBinding&&)=default;
    RouteMetricsBinding(const RouteMetricsBinding&)=delete;RouteMetricsBinding& operator=(const RouteMetricsBinding&)=delete;
    ~RouteMetricsBinding(){if(!password.empty())SecureZeroMemory(password.data(),password.size());}
};
std::optional<RouteMetricsBinding> prepare_route_metrics(Json& config,std::vector<RouteTrafficGroup> groups)noexcept{
    if(groups.empty())return {};
    try{
        struct Socket{SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}} socket_handle;
        socket_handle.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(socket_handle.s==INVALID_SOCKET)return {};
        BOOL exclusive=TRUE;if(setsockopt(socket_handle.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)))return {};
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(socket_handle.s,reinterpret_cast<sockaddr*>(&a),sizeof(a)))return {};
        int size=sizeof(a);if(getsockname(socket_handle.s,reinterpret_cast<sockaddr*>(&a),&size))return {};
        RouteMetricsBinding binding;binding.port=ntohs(a.sin_port);binding.groups=std::move(groups);
        std::array<unsigned char,24> random{};if(BCryptGenRandom(nullptr,random.data(),static_cast<ULONG>(random.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return {};
        for(auto c:random){binding.password+="0123456789abcdef"[c>>4];binding.password+="0123456789abcdef"[c&15];}SecureZeroMemory(random.data(),random.size());
        auto amended=config;MetricsConfigWipe wipe_amended{amended};add_private_route_metrics(amended,binding.port,binding.password);auto result=std::optional<RouteMetricsBinding>(std::move(binding));config=std::move(amended);return result;
    }catch(...){return {};}
}
bool metrics_listener_owned(HANDLE process,DWORD pid,unsigned short port)noexcept{
    try{
        if(!process||GetProcessId(process)!=pid||WaitForSingleObject(process,0)!=WAIT_TIMEOUT||!port)return false;
        DWORD bytes=0;GetExtendedTcpTable(nullptr,&bytes,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!bytes||bytes>8*1024*1024)return false;
        std::vector<unsigned char> raw(bytes);if(GetExtendedTcpTable(raw.data(),&bytes,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return false;
        const auto* table=reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(raw.data());unsigned matches=0;
        for(DWORD i=0;i<table->dwNumEntries;++i){const auto& row=table->table[i];if(ntohs(static_cast<unsigned short>(row.dwLocalPort))==port){if(row.dwOwningPid!=pid||row.dwLocalAddr!=htonl(INADDR_LOOPBACK))return false;++matches;}}
        return matches==1&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }catch(...){return false;}
}
struct MetricsQuery {
    HANDLE process=nullptr;DWORD pid=0;unsigned short port=0;std::stop_token stop;std::string body;
    ~MetricsQuery(){if(!body.empty())SecureZeroMemory(body.data(),body.size());}
};
size_t metrics_body(char* ptr,size_t size,size_t count,void* user){
    auto& c=*static_cast<MetricsQuery*>(user);constexpr std::size_t cap=128*1024;if(c.stop.stop_requested()||(size&&count>cap/size))return 0;const auto n=size*count;if(n>cap-c.body.size())return 0;
    try{c.body.append(ptr,n);return n;}catch(...){return 0;}
}
int metrics_progress(void* user,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<MetricsQuery*>(user)->stop.stop_requested()?1:0;}
curl_socket_t metrics_socket(void* user,curlsocktype purpose,struct curl_sockaddr* address){
    const auto& c=*static_cast<MetricsQuery*>(user);if(purpose!=CURLSOCKTYPE_IPCXN||!address||address->family!=AF_INET||address->addrlen<sizeof(sockaddr_in)||c.stop.stop_requested()||!metrics_listener_owned(c.process,c.pid,c.port))return CURL_SOCKET_BAD;
    const auto* a=reinterpret_cast<const sockaddr_in*>(&address->addr);if(a->sin_addr.s_addr!=htonl(INADDR_LOOPBACK)||ntohs(a->sin_port)!=c.port)return CURL_SOCKET_BAD;
    return socket(address->family,address->socktype,address->protocol);
}
std::string query_route_metrics(HANDLE process,DWORD pid,const RouteMetricsBinding& b,std::stop_token stop,unsigned short destination=1,bool incorrect=false)noexcept{
    try{
        if(stop.stop_requested()||!metrics_listener_owned(process,pid,b.port))return {};
        struct Runtime{CURLcode code=curl_global_init(CURL_GLOBAL_DEFAULT);~Runtime(){if(code==CURLE_OK)curl_global_cleanup();}};static Runtime runtime;if(runtime.code!=CURLE_OK)return {};
        struct Easy{CURL* h=curl_easy_init();~Easy(){if(h)curl_easy_cleanup(h);}} easy;if(!easy.h)return {};
        MetricsQuery context{process,pid,b.port,stop};const auto proxy="127.0.0.1:"+std::to_string(b.port),url="http://127.0.0.1:"+std::to_string(destination)+"/debug/vars";
        auto set=[&](CURLoption option,auto value){return curl_easy_setopt(easy.h,option,value)==CURLE_OK;};
        if(!set(CURLOPT_URL,url.c_str())||!set(CURLOPT_PROXY,proxy.c_str())||!set(CURLOPT_PROXYTYPE,static_cast<long>(CURLPROXY_SOCKS5))||!set(CURLOPT_NOPROXY,"")||!set(CURLOPT_PROXYUSERNAME,"contour-metrics")||!set(CURLOPT_PROXYPASSWORD,incorrect?"invalid-owned-fixture-password":b.password.c_str())||!set(CURLOPT_SOCKS5_AUTH,static_cast<long>(CURLAUTH_BASIC))||!set(CURLOPT_PROTOCOLS_STR,"http")||!set(CURLOPT_FOLLOWLOCATION,0L)||!set(CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED))||!set(CURLOPT_CONNECTTIMEOUT_MS,900L)||!set(CURLOPT_TIMEOUT_MS,1800L)||!set(CURLOPT_NOSIGNAL,1L)||!set(CURLOPT_WRITEFUNCTION,metrics_body)||!set(CURLOPT_WRITEDATA,&context)||!set(CURLOPT_XFERINFOFUNCTION,metrics_progress)||!set(CURLOPT_XFERINFODATA,&context)||!set(CURLOPT_NOPROGRESS,0L)||!set(CURLOPT_OPENSOCKETFUNCTION,metrics_socket)||!set(CURLOPT_OPENSOCKETDATA,&context))return {};
        long status=0;if(curl_easy_perform(easy.h)!=CURLE_OK||curl_easy_getinfo(easy.h,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK||status!=200||stop.stop_requested()||!metrics_listener_owned(process,pid,b.port))return {};
        return std::move(context.body);
    }catch(...){return {};}
}
class RouteMetricsCollector {
    Handle process_;DWORD pid_=0;unsigned short last_port_=0;std::optional<RouteMetricsBinding> binding_;std::jthread worker_;mutable std::mutex mutex_;std::vector<RouteTrafficRow> rows_;std::uint64_t tick_=0;
public:
    bool install(HANDLE process,DWORD pid,std::optional<RouteMetricsBinding> binding)noexcept{
        try{if(!binding||!DuplicateHandle(GetCurrentProcess(),process,GetCurrentProcess(),&process_.h,0,FALSE,DUPLICATE_SAME_ACCESS))return false;pid_=pid;last_port_=binding->port;binding_=std::move(binding);return true;}catch(...){process_.close();return false;}
    }
    void ready()noexcept{
        if(!binding_||worker_.joinable())return;
        try{worker_=std::jthread([this](std::stop_token stop){
            try{Winsock winsock;RouteTrafficAccumulator accumulator(binding_->groups);
                while(!stop.stop_requested()){
                    auto raw=query_route_metrics(process_.h,pid_,*binding_,stop);SecureStringWipe wipe_raw{raw};const auto tick=GetTickCount64();auto rows=accumulator.observe(raw,tick);if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());
                    if(stop.stop_requested())break;{std::lock_guard lock(mutex_);rows_=std::move(rows);tick_=tick;}
                    for(int n=0;n<20&&!stop.stop_requested();++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }catch(...){}
        });}catch(...){}
    }
    void request_stop()noexcept{if(worker_.joinable())worker_.request_stop();}
    void finish()noexcept{request_stop();try{if(worker_.joinable())worker_.join();}catch(...){}binding_.reset();process_.close();pid_=0;std::lock_guard lock(mutex_);rows_.clear();tick_=0;}
    ~RouteMetricsCollector(){finish();}
    std::vector<RouteTrafficRow> snapshot()const{
        std::lock_guard lock(mutex_);const auto now=GetTickCount64();if(!tick_||now<tick_||now-tick_>4500)return {};return rows_;
    }
    bool fixture_listener_absent()const noexcept{
        try{if(!last_port_||binding_||process_.h)return false;DWORD size=0;GetExtendedTcpTable(nullptr,&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!size||size>8*1024*1024)return false;std::vector<unsigned char> raw(size);if(GetExtendedTcpTable(raw.data(),&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return false;const auto* t=reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(raw.data());for(DWORD i=0;i<t->dwNumEntries;++i)if(ntohs(static_cast<unsigned short>(t->table[i].dwLocalPort))==last_port_)return false;return true;}catch(...){return false;}
    }
    bool fixture_isolated(unsigned short owned_port)const{
        if(!binding_||!owned_port||owned_port==1||owned_port==binding_->port)return false;
        auto good=query_route_metrics(process_.h,pid_,*binding_,{});SecureStringWipe wipe_good{good};auto wrong=query_route_metrics(process_.h,pid_,*binding_,{},1,true);SecureStringWipe wipe_wrong{wrong};auto escaped=query_route_metrics(process_.h,pid_,*binding_,{},owned_port);SecureStringWipe wipe_escaped{escaped};
        return !good.empty()&&wrong.empty()&&escaped.empty();
    }
};

}
struct NativeTunnelRun::Impl {
    Handle process,job;DWORD pid=0;GUID guid{};std::wstring name;std::unique_ptr<NativeGateway> bridge;std::vector<std::unique_ptr<NativeGateway>> dns_bridges;std::vector<std::shared_ptr<void>> dns_processes;std::vector<std::unique_ptr<NativeGateway>> card_pools;std::vector<CardPoolTelemetry> card_meta;RouteMetricsCollector metrics;
    std::vector<Prefix> routes,addresses,dns_addresses;std::vector<std::string> baseline,baseline_dns;std::set<std::wstring> guard_baseline;
    Json acknowledged_baseline,rollback_receipt={{"restored",true},{"no_mutation",true},{"graceful",true}};bool rollback_verified=true;std::string readiness_issue;std::function<void(const std::string&)> stage_observer;
    void notify(const std::string& stage)noexcept{if(stage_observer)try{stage_observer(stage);}catch(...){}}
    std::optional<RouteConnectivity> direct_control_before;std::optional<Url> direct_control_fixture;unsigned direct_control_mask=0;
    PhysicalRouteDriftGuard physical_guard;PhysicalDriftState physical_state=PhysicalDriftState::unavailable;std::string physical_guid;std::uint64_t physical_next_ms=0;
    bool full=false,started=false,pending_restore=false;TunnelRunPhase phase=TunnelRunPhase::off;std::string error;
    std::chrono::steady_clock::time_point deadline;
    bool readiness(){
        readiness_issue.clear();NET_LUID luid{};if(ConvertInterfaceGuidToLuid(&guid,&luid)!=NO_ERROR){readiness_issue="Exact Wintun adapter is not present";return false;}
        wchar_t alias[IF_MAX_STRING_SIZE+1]{};if(ConvertInterfaceLuidToAlias(&luid,alias,IF_MAX_STRING_SIZE+1)!=NO_ERROR||name!=alias){readiness_issue="Wintun adapter identity or alias mismatch";return false;}
        for(const auto& r:routes)if(!route_exists(luid,r)){readiness_issue="Expected tunnel route not installed";return false;}
        for(const auto& a:addresses)if(!address_exists(luid,a)){readiness_issue="Expected tunnel address not installed";return false;}
        if(full){if(!dns_present(luid,dns_addresses.at(0),dns_addresses.at(1))){readiness_issue="Expected tunnel DNS peers not installed";return false;}
            if(!best_route(luid,Prefix::parse("198.18.100.2/32"))||!best_route(luid,Prefix::parse("2001:db8::1234/128"))){readiness_issue="Windows selected another route for tunnel control prefixes";return false;}
            if(!owned_guard(guard_baseline,luid)){readiness_issue="Owned WFP guard not confirmed";return false;}return true;
        }
        if(default_routes()!=baseline){readiness_issue="Default route baseline changed";return false;}if(xray_sublayers()!=guard_baseline){readiness_issue="WFP baseline changed";return false;}return true;
    }
    std::string rollback_summary()const{auto state=[&](const char* key){auto it=rollback_receipt.find(key);return it==rollback_receipt.end()||!it->is_boolean()?std::string("unknown"):it->get<bool>()?"ok":"not confirmed";};return "rollback: core="+state("core_exited")+", adapter="+state("adapter_absent")+", routes="+state("routes_match")+", DNS="+state("dns_match")+", WFP="+state("wfp_match");}
    bool stop() noexcept{
        direct_control_before.reset();direct_control_fixture.reset();direct_control_mask=0;metrics.request_stop();
        if(!started&&!pending_restore){process.close();job.close();metrics.finish();bridge.reset();dns_bridges.clear();const bool had_dns=!dns_processes.empty()||rollback_receipt.contains("dns_bridges_exited");bool dns_exited=true;for(auto& child:dns_processes)dns_exited&=WaitForSingleObject(child.get(),4000)==WAIT_OBJECT_0;if(dns_exited)dns_processes.clear();card_pools.clear();card_meta.clear();phase=TunnelRunPhase::off;if(rollback_receipt.value("no_mutation",false)){rollback_verified=dns_exited;rollback_receipt={{"restored",dns_exited},{"no_mutation",true},{"graceful",dns_exited}};if(had_dns)rollback_receipt["dns_bridges_exited"]=dns_exited;}return rollback_verified;}
        notify("rollback");bool graceful=rollback_receipt.value("no_mutation",false)||rollback_receipt.value("graceful",true);bool core_exited=true;DWORD core_code=rollback_receipt.value("core_exit_code",0u);
        if(process.h&&WaitForSingleObject(process.h,0)==WAIT_TIMEOUT){
            graceful=job.h&&GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT,pid)!=FALSE&&WaitForSingleObject(process.h,10000)==WAIT_OBJECT_0;
            if(!graceful&&job.h){TerminateJobObject(job.h,1);WaitForSingleObject(process.h,1500);}
        }else if(process.h)graceful=false;
        job.close(); // KILL_ON_JOB_CLOSE is independent of console acknowledgement.
        if(process.h){core_exited=WaitForSingleObject(process.h,4000)==WAIT_OBJECT_0;if(!core_exited){TerminateProcess(process.h,1);core_exited=WaitForSingleObject(process.h,1500)==WAIT_OBJECT_0;}if(core_exited){GetExitCodeProcess(process.h,&core_code);process.close();pid=0;}}
        bridge.reset();dns_bridges.clear();card_pools.clear();card_meta.clear();started=false;
        const bool had_dns=!dns_processes.empty()||rollback_receipt.contains("dns_bridges_exited");bool dns_exited=true;for(auto& child:dns_processes)dns_exited&=WaitForSingleObject(child.get(),4000)==WAIT_OBJECT_0;if(dns_exited)dns_processes.clear();core_exited&=dns_exited;
        bool restored=false;Json checks={{"adapter_absent",nullptr},{"routes_match",nullptr},{"dns_match",nullptr},{"wfp_match",nullptr},{"restored",false}};
        try{const auto routes_hash=recovery_digest(baseline),dns_hash=recovery_digest(baseline_dns),wfp_hash=guard_digest(guard_baseline);auto until=std::chrono::steady_clock::now()+std::chrono::seconds(8);
            do{checks=restoration_checks(guid,routes_hash,dns_hash,wfp_hash);restored=core_exited&&checked_true(checks,"restored");if(restored)break;std::this_thread::sleep_for(std::chrono::milliseconds(150));}while(std::chrono::steady_clock::now()<until);
        }catch(...){restored=false;}rollback_receipt=std::move(checks);rollback_receipt["restored"]=restored;rollback_receipt["core_exited"]=core_exited;if(had_dns)rollback_receipt["dns_bridges_exited"]=dns_exited;if(core_exited)rollback_receipt["core_exit_code"]=core_code;rollback_receipt["graceful"]=graceful;rollback_receipt["no_mutation"]=false;rollback_verified=restored;
        metrics.finish();pending_restore=!restored;phase=graceful&&restored?TunnelRunPhase::off:TunnelRunPhase::error;
        if(!restored)error="Tunnel stop: "+rollback_summary();
        else if(!graceful)error="Tunnel ended without graceful acknowledgement; "+rollback_summary();
        else error.clear();return graceful&&restored;
    }
    void fail(const std::string& message){stop();const auto restored=rollback_verified;const auto detail=rollback_receipt.value("no_mutation",false)?std::string("no route mutation"):(rollback_summary()+(rollback_receipt.value("graceful",false)?"":"; no graceful acknowledgement"));phase=TunnelRunPhase::error;error=message+"; "+detail+(restored?"; restoration confirmed":"; restoration not confirmed");}
    void launch(const std::filesystem::path& exe,const Json& config,const std::string& name_value,const std::string& guid_value,std::vector<Prefix> expected_routes,std::vector<Prefix> expected_addresses,bool full_mode,const std::filesystem::path& diagnostic_log={},std::vector<std::unique_ptr<NativeGateway>> prepared_dns={},std::vector<std::shared_ptr<void>> prepared_processes={},const SystemDnsBinding* expected_dns=nullptr){
        if(!stop())throw std::runtime_error("Previous tunnel baseline not restored");
        dns_bridges=std::move(prepared_dns);dns_processes=std::move(prepared_processes);
        try{
            if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty())throw std::runtime_error(compatibility);
            Winsock winsock;
            if(!exe.is_absolute()||!elevated()||!GetConsoleCP())throw std::runtime_error("Tunnel requires an explicitly elevated console host");
            name=std::wstring(name_value.begin(),name_value.end());guid=parse_guid(guid_value);
            NET_LUID existing{};if(ConvertInterfaceGuidToLuid(&guid,&existing)==NO_ERROR||ConvertInterfaceAliasToLuid(name.c_str(),&existing)==NO_ERROR)throw std::runtime_error("Tunnel identity already exists");
            routes=std::move(expected_routes);addresses=std::move(expected_addresses);full=full_mode;dns_addresses.clear();
            if(full){auto dns=config.at("inbounds").at(0).at("settings").at("dns");if(dns.size()!=2)throw std::runtime_error("Expected two TUN DNS peers");dns_addresses.push_back(Prefix::parse(dns.at(0).get<std::string>()+"/32"));dns_addresses.push_back(Prefix::parse(dns.at(1).get<std::string>()+"/128"));if(equal_addr(dns_addresses[0].address,addresses.at(0).address)||equal_addr(dns_addresses[1].address,addresses.at(1).address))throw std::runtime_error("DNS must target TUN peer addresses");}
            baseline=default_routes();baseline_dns=dns_inventory();guard_baseline=xray_sublayers();
            if(expected_dns){const auto actual=read_system_dns_binding();if(actual.interface_alias!=expected_dns->interface_alias||actual.physical_identity!=expected_dns->physical_identity||actual.peers!=expected_dns->peers)throw std::runtime_error("System DNS: physical adapter or resolver order changed before launch; system routes unchanged");}
            physical_guid=guid_value;physical_guard.start(full?read_physical_route_network():PhysicalRouteObservation{});physical_state=physical_guard.available()?PhysicalDriftState::stable:PhysicalDriftState::unavailable;physical_next_ms=GetTickCount64()+1500;
            if(!acknowledged_baseline.is_null()&&!acknowledged_baseline.empty()){if(!valid_route_recovery_baseline(acknowledged_baseline)||acknowledged_baseline.at("guid")!=guid_value||acknowledged_baseline.at("routes")!=recovery_digest(baseline)||acknowledged_baseline.at("dns")!=recovery_digest(baseline_dns)||acknowledged_baseline.at("wfp")!=guard_digest(guard_baseline))throw std::runtime_error("Network baseline changed before tunnel launch; no routes changed");}
            if(full&&!guard_baseline.empty())throw std::runtime_error("Another Xray WFP tunnel is running");
            Handle core,driver;core.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
            auto driver_path=exe.parent_path()/L"wintun.dll";driver.h=CreateFileW(driver_path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
            if(core.h==INVALID_HANDLE_VALUE||!verify_native_file(core.h)||driver.h==INVALID_HANDLE_VALUE||!verify_native_file(driver.h,"e5da8447dc2c320edc0fc52fa01885c103de8c118481f683643cacc3220dafce")||!signed_wintun(driver_path))throw std::runtime_error("Pinned Xray / signed Wintun verification failed");
            auto payload=config.dump();SecureStringWipe wipe_payload{payload};if(payload.empty()||payload.size()>512*1024)throw std::runtime_error("Tunnel config exceeds bound");
            SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};Handle input,writer,nul;
            if(!CreatePipe(&input.h,&writer.h,&security,65536)||!SetHandleInformation(writer.h,HANDLE_FLAG_INHERIT,0))throw std::runtime_error("Tunnel stdin pipe failed");
            nul.h=diagnostic_log.empty()?CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr):CreateFileW(diagnostic_log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(nul.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Tunnel output unavailable");
            job.h=CreateJobObjectW(nullptr,nullptr);if(!job.h)throw std::runtime_error("Tunnel job creation failed");
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("Tunnel job supervision");
            Attributes attributes;HANDLE allowed[]={input.h,nul.h};
            if(!UpdateProcThreadAttribute(attributes.p,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowed,sizeof(allowed),nullptr,nullptr))throw std::runtime_error("Tunnel child handles");
            STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;start.StartupInfo.hStdInput=input.h;start.StartupInfo.hStdOutput=nul.h;start.StartupInfo.hStdError=nul.h;start.lpAttributeList=attributes.p;
            PROCESS_INFORMATION proc{};std::wstring command=L"\""+exe.wstring()+L"\" run -config stdin:";
            if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NEW_PROCESS_GROUP|EXTENDED_STARTUPINFO_PRESENT,nullptr,exe.parent_path().c_str(),&start.StartupInfo,&proc))throw std::runtime_error("Tunnel process launch failed");
            process.h=proc.hProcess;pid=proc.dwProcessId;Handle thread{proc.hThread};
            if(!AssignProcessToJobObject(job.h,process.h)){TerminateProcess(process.h,1);throw std::runtime_error("Tunnel job assignment failed");}
            started=true;pending_restore=true;rollback_verified=false;rollback_receipt={{"restored",false},{"no_mutation",false},{"graceful",false}};input.close();
            // Resume first: larger configurations must not deadlock a bounded anonymous pipe.
            if(ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("Tunnel child resume failed");
            DWORD sent=0;BOOL ok=FALSE;std::atomic_bool delivered{false};
            std::thread transfer([&]{ok=WriteFile(writer.h,payload.data(),static_cast<DWORD>(payload.size()),&sent,nullptr);delivered=true;});
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(!delivered&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(std::chrono::milliseconds(25));
            if(!delivered){TerminateJobObject(job.h,1);job.close();}
            transfer.join();SecureZeroMemory(payload.data(),payload.size());writer.close();
            if(!ok||sent!=payload.size())throw std::runtime_error("Tunnel config delivery failed");
            deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);phase=TunnelRunPhase::starting;
        }catch(const std::exception& e){fail(e.what());}
    }
};
NativeTunnelRun::NativeTunnelRun():p_(std::make_unique<Impl>()){}
NativeTunnelRun::~NativeTunnelRun(){stop();}
std::uint32_t NativeTunnelRun::terminate_owned_dns_fixture(){auto& p=*p_;if(!p.full||!p.name.starts_with(L"ContourLabFull-")||p.phase!=TunnelRunPhase::ready||p.dns_bridges.empty())throw std::runtime_error("Owned full DNS fixture required");return p.dns_bridges.front()->terminate_owned_dns_fixture();}
bool NativeTunnelRun::stop()noexcept{return p_->stop();}
std::string NativeTunnelRun::error()const{return p_->error;}
bool NativeTunnelRun::rollback_confirmed()const{return p_->rollback_verified;}
void NativeTunnelRun::set_stage_observer(std::function<void(const std::string&)> observer){p_->stage_observer=std::move(observer);}
Json NativeTunnelRun::rollback_status()const{return p_->rollback_receipt;}
std::vector<CardPoolTelemetry> NativeTunnelRun::card_pool_telemetry()const{
    const auto& p=*p_;
    if(p.phase!=TunnelRunPhase::ready||p.card_pools.size()!=p.card_meta.size())return {};
    auto result=p.card_meta;
    for(std::size_t i=0;i<result.size();++i){
        auto& item=result[i];const auto& pool=*p.card_pools[i];
        if(!item.score_best){item.preferred=pool.rotation_slot();continue;}
        auto snapshot=pool.rating_snapshot();if(!snapshot||snapshot->ratings.size()!=item.count)return {};
        item.preferred=snapshot->preferred;item.ratings.clear();
        for(const auto& r:snapshot->ratings)item.ratings.push_back({static_cast<unsigned>(r.score(snapshot->now_ms)),r.median(),r.successes,r.checks,r.eligible(snapshot->now_ms,180000)});
        if(item.preferred&&!item.ratings[*item.preferred].eligible)item.preferred.reset();
    }
    return result;
}
std::vector<RouteTrafficRow> NativeTunnelRun::route_traffic()const{return p_->phase==TunnelRunPhase::ready?p_->metrics.snapshot():std::vector<RouteTrafficRow>{};}
bool NativeTunnelRun::verify_owned_metrics_fixture(unsigned short owned_port)const{
    wchar_t ci[8]{},hosted[32]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted"||!p_->name.starts_with(L"ContourLabFull-")||p_->phase!=TunnelRunPhase::ready)return false;
    // Owned dummy credential only: prove both guards run on an exception, not only the successful launch path.
    Json dummy={{"inbounds",Json::array({Json{{"tag","contour-private-metrics-in"},{"settings",{{"accounts",Json::array({Json{{"pass",std::string(48,'a')}}})}}}}})}};
    std::string dummy_payload="owned-dummy-payload";try{MetricsConfigWipe config_guard{dummy};SecureStringWipe payload_guard{dummy_payload};throw std::runtime_error("Owned exception cleanup test");}catch(...){}
    if(!dummy["inbounds"][0]["settings"]["accounts"][0]["pass"].get_ref<std::string&>().empty()||!std::all_of(dummy_payload.begin(),dummy_payload.end(),[](char c){return c==0;}))return false;
    return p_->metrics.fixture_isolated(owned_port);
}
bool NativeTunnelRun::owned_metrics_fixture_closed()const{
    wchar_t ci[8]{},hosted[32]{};return GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)==4&&std::wstring(ci)==L"true"&&GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)==13&&std::wstring(hosted)==L"github-hosted"&&p_->name.starts_with(L"ContourLabFull-")&&p_->phase==TunnelRunPhase::off&&p_->metrics.fixture_listener_absent();
}
void NativeTunnelRun::start(const std::filesystem::path& exe,const TunnelOptions& plan,const Json& acknowledged,std::stop_token stop){p_->acknowledged_baseline=acknowledged;start_common(exe,plan,false,{},stop);}
void NativeTunnelRun::start_common(const std::filesystem::path& exe,const TunnelOptions& plan,bool fixture,const std::filesystem::path& log,std::stop_token stop,std::optional<Url> fixture_control){
    try{
        Winsock w;if(!p_->stop())throw std::runtime_error("Previous tunnel baseline not restored");if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");p_->rollback_verified=true;p_->rollback_receipt={{"restored",true},{"no_mutation",true},{"graceful",true}};p_->notify("preflight");
        validate_tunnel_options(plan);auto profiles=tunnel_bridge_profiles(plan);auto bound=plan;
        std::optional<SystemDnsBinding> system_dns;
        auto groups=tunnel_card_pools(plan);std::vector<CardPoolTelemetry> card_meta;
        for(const auto& g:groups){CardPoolTelemetry row;row.card_ids=g.card_ids;row.rotation_seconds=g.rotation_seconds;row.score_best=g.score_best;row.count=g.profiles.size();card_meta.push_back(std::move(row));}
        std::vector<std::unique_ptr<NativeGateway>> card_pools;
        std::vector<GatewayProfile> resolved_local;
        std::vector<std::string> internal_paths;
        // Resolve selected proxy endpoints before changing the system default route.
        // Bounded native DNS queries run concurrently once per distinct hostname.
        if(!groups.empty()){
            internal_paths.push_back(canonical_executable(exe));
            bool alternate=false;
            std::map<std::string,std::future<std::vector<std::string>>> pending;
            auto numeric=[](const std::string& host){IN_ADDR a{};IN6_ADDR b{};return InetPtonA(AF_INET,host.c_str(),&a)==1||InetPtonA(AF_INET6,host.c_str(),&b)==1;};
            for(const auto& group:groups)for(const auto& profile:group.profiles){
                alternate|=profile.requires_singbox();
                if(!numeric(profile.host)&&!pending.contains(profile.host)){
                    auto host=profile.host;
                    pending.emplace(host,std::async(std::launch::async,[host,stop]{return resolve_source_host(host,stop);}));
                }
            }
            if(alternate)internal_paths.push_back(canonical_executable(exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe"));
            std::map<std::string,std::string> addresses;
            for(auto& [host,result]:pending){if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");auto ips=result.get();if(ips.empty()||!numeric(ips.front()))throw std::runtime_error("Card rotation endpoint DNS lookup failed");addresses.emplace(host,ips.front());}
            for(auto& group:groups){if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");
                for(auto& profile:group.profiles)if(!numeric(profile.host)){
                    if((profile.transport=="ws"||profile.transport=="xhttp"||profile.transport=="httpupgrade"||profile.transport=="grpc")&&profile.transport_host.empty())profile.transport_host=profile.host;
                    profile.host=addresses.at(profile.host);
                }
                auto pool=std::make_unique<NativeGateway>();
                if(fixture)pool->start_pool_fixture(exe,group.profiles,group.rotation_seconds?3u:0u,group.score_best);
                else pool->start_pool(exe,group.profiles,group.rotation_seconds,group.score_best);
                card_pools.push_back(std::move(pool));
            }
        }
        std::unique_ptr<NativeGateway> bridge;
        auto pool_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        if(!profiles.empty()){
            auto actual=exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe";
            auto path=canonical_executable(actual);
            // Validate actual executable scope before any route changes. Resolve selected endpoint hosts
            // before the tunnel is activated; preserve the original TLS server name.
            for(auto& profile:profiles){if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");
                IN_ADDR ipv4{};IN6_ADDR ipv6{};
                if(InetPtonA(AF_INET,profile.host.c_str(),&ipv4)==1||InetPtonA(AF_INET6,profile.host.c_str(),&ipv6)==1)continue;
                ADDRINFOA hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;ADDRINFOA* list=nullptr;
                if(getaddrinfo(profile.host.c_str(),nullptr,&hints,&list)!=0||!list)throw std::runtime_error("Alternate core endpoint DNS lookup failed");
                std::string numeric;for(auto* item=list;item;item=item->ai_next){char buffer[INET6_ADDRSTRLEN]{};const void* address=nullptr;
                    if(item->ai_family==AF_INET)address=&reinterpret_cast<sockaddr_in*>(item->ai_addr)->sin_addr;
                    else if(item->ai_family==AF_INET6)address=&reinterpret_cast<sockaddr_in6*>(item->ai_addr)->sin6_addr;
                    if(address&&InetNtopA(item->ai_family,const_cast<void*>(address),buffer,sizeof(buffer))){numeric=buffer;break;}}
                freeaddrinfo(list);if(numeric.empty())throw std::runtime_error("Alternate core endpoint has no usable IP");profile.host=std::move(numeric);
            }
            bridge=std::make_unique<NativeGateway>();bridge->start_singbox(exe,profiles);
            pool_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while(!stop.stop_requested()&&bridge->poll()==GatewayPhase::starting&&std::chrono::steady_clock::now()<pool_deadline)std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");if(bridge->poll()!=GatewayPhase::listening)throw std::runtime_error("Alternate core listener failed: "+bridge->error());
            std::vector<GatewayProfile> local;for(std::size_t n=0;n<profiles.size();++n)local.push_back(bridge->local_profile(n));
            bound=tunnel_bind_bridge(bound,path,local);
        }
        if(!card_pools.empty()){
            auto until=pool_deadline;
            for(;;){
                if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");bool ready=true;for(auto& pool:card_pools){auto phase=pool->poll();if(phase==GatewayPhase::error||phase==GatewayPhase::off)throw std::runtime_error("Card rotation pool failed: "+pool->error());ready&=phase==GatewayPhase::listening;}
                if(ready)break;if(std::chrono::steady_clock::now()>=until)throw std::runtime_error("Card rotation pool startup timeout");
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            for(auto& pool:card_pools){auto binding=pool->probe_binding();if(!binding||!binding->valid())throw std::runtime_error("Card rotation pool owner not confirmed");
                resolved_local.push_back(GatewayProfile::parse("socks5://"+binding->user()+":"+binding->password()+"@127.0.0.1:"+std::to_string(binding->port())));}
            bound=tunnel_bind_card_pools(bound,resolved_local,internal_paths);
        }
        // Deduplicate exact transport+endpoint: one persistent bridge and numeric bootstrap per group before route mutation.
        std::vector<std::unique_ptr<NativeGateway>> dns_bridges;std::vector<std::shared_ptr<void>> dns_processes;std::map<std::pair<std::string,bool>,std::string> bootstrap;
        struct DnsGroup{std::vector<std::string> domains;std::vector<std::size_t> policies;bool custom=false;};
        std::map<std::pair<std::string,std::string>,DnsGroup> dns_groups;
        for(std::size_t i=0;i<bound.smart_dns.size();++i){auto& policy=bound.smart_dns[i];if(!smart_dns_uses_bridge(policy))continue;auto& g=dns_groups[{policy.transport,policy.doh_url}];g.custom|=custom_dns_id(policy.provider_id);g.policies.push_back(i);g.domains.insert(g.domains.end(),policy.domains.begin(),policy.domains.end());}
        for(const auto& [key,g]:dns_groups){
            if(stop.stop_requested()||dns_bridges.size()>=8)throw std::runtime_error("Protected DNS bridge limit (8 endpoints) or cancellation; no route mutation");
            auto ep=key.first=="doh"?parse_custom_dns_endpoint(key.second,key.first,!fixture):parse_secure_dns_endpoint(key.second,key.first=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq,!fixture);
            if(fixture){if(ep.host!="127.0.0.1")throw std::runtime_error("Owned local DNS fixture required");ep.pinned_peer=ep.host;}
            else{
                const auto bootstrap_key=std::make_pair(ep.host,g.custom);if(!bootstrap.contains(bootstrap_key)){std::vector<std::string> peers;if(public_source_ipv4(ep.host)||public_source_ipv6(ep.host))peers.push_back(ep.host);else peers=resolve_source_host(ep.host,stop);
                    if(g.custom)bootstrap.emplace(bootstrap_key,choose_public_source_address(peers));else{auto found=std::find_if(peers.begin(),peers.end(),[](const auto& ip){return public_source_ipv4(ip)||public_source_ipv6(ip);});if(found==peers.end())throw std::runtime_error("Selected DNS resolver public bootstrap failed; no route mutation");bootstrap.emplace(bootstrap_key,*found);}}
                ep.pinned_peer=bootstrap.at(bootstrap_key);
            }
            auto local=std::make_unique<NativeGateway>();local->start_dns_route(exe,ep,g.domains,fixture);
            auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while(!stop.stop_requested()&&local->poll()==GatewayPhase::starting&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if(stop.stop_requested()||local->poll()!=GatewayPhase::listening||!local->port())throw std::runtime_error("Protected DNS bridge listener failed: "+local->error());
            auto process=local->owned_dns_process();if(!process)throw std::runtime_error("Protected DNS bridge owner not confirmed");
            for(auto i:g.policies)bound.smart_dns[i].local_dns_port=local->port();dns_processes.push_back(std::move(process));dns_bridges.push_back(std::move(local));
        }
        if(!dns_bridges.empty()){
            auto path=canonical_executable(exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe");
            if(std::find(bound.internal_direct.begin(),bound.internal_direct.end(),path)==bound.internal_direct.end())bound.internal_direct.push_back(path);
        }
        if(plan.system_common_dns){
            p_->notify("system-dns-physical-binding");
            system_dns=read_system_dns_binding();
            if(fixture){wchar_t hosted[32]{};if(GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted"||plan.runtime_system_dns!=std::vector<std::string>{"127.0.0.1"}||plan.runtime_system_dns_port<1024)throw std::runtime_error("Owned system DNS fixture required");}
            else{if(!plan.runtime_system_dns.empty()||!plan.runtime_egress_interface.empty()||plan.runtime_system_dns_port!=53)throw std::runtime_error("System DNS binding must be observed in elevated host");bound.runtime_system_dns=system_dns->peers;bound.runtime_system_dns_port=53;}
            bound.runtime_egress_interface=system_dns->interface_alias;
        }
        // On a selective Smart DNS route with explicit direct fallback, prove
        // ordinary connectivity before changing routes. Do not probe any host
        // covered by the user's domain policy. Fixtures never contact public sites.
        std::optional<RouteConnectivity> before;unsigned mask=0;
        if(fixture_control){if(!fixture||!plan.system_common_dns||!fixture_control->secure()||fixture_control->host!="127.0.0.1")throw std::runtime_error("Owned ordinary HTTPS fixture required");mask=1;p_->notify("ordinary-https-before");before=probe_route_connectivity_fixture({*fixture_control,*fixture_control,*fixture_control},mask,stop);if(!route_connectivity_healthy(*before))throw std::runtime_error("Owned ordinary HTTPS fixture before failed");}
        if(!fixture&&plan.allow_direct_default&&plan.default_exit&&plan.default_exit->protocol=="direct"&&!plan.smart_dns.empty()){
            mask=7;const auto& hosts=route_control_hosts();
            for(unsigned i=0;i<hosts.size();++i)for(const auto& card:plan.cards)for(const auto& raw:card.domains){
                const auto domain=normalize_card_domain(raw);
                if(hosts[i]==domain||hosts[i].ends_with("."+domain))mask&=~(1u<<i);
            }
            if(!mask)throw std::runtime_error("No independent ordinary Internet control domain outside the selected cards; tunnel not started");
            p_->notify("ordinary-https-before");before=probe_route_connectivity(mask,stop);
            if(!route_connectivity_healthy(*before))throw std::runtime_error("Ordinary HTTPS control before Smart DNS failed: "+route_connectivity_detail(*before)+"; system routes unchanged");
        }
        if(stop.stop_requested())throw std::runtime_error("Route start cancelled before mutation");p_->notify("tunnel-launch");std::vector<RouteTrafficGroup> traffic;auto cfg=tunnel_config(bound,fixture?nullptr:&traffic);MetricsConfigWipe wipe_config{cfg};for(const auto& group:card_meta)merge_route_traffic_groups(traffic,group.card_ids);auto metrics=prepare_route_metrics(cfg,std::move(traffic));if(fixture)cfg["log"]["loglevel"]="debug";p_->launch(exe,cfg,plan.interface_name,plan.guid,{Prefix::parse("0.0.0.0/0"),Prefix::parse("::/0")},{Prefix::parse(plan.gateway4),Prefix::parse(plan.gateway6)},true,log,std::move(dns_bridges),std::move(dns_processes),system_dns?&*system_dns:nullptr);wipe_metrics_config(cfg);
        if(p_->phase==TunnelRunPhase::starting){p_->metrics.install(p_->process.h,p_->pid,std::move(metrics));p_->bridge=std::move(bridge);p_->card_pools=std::move(card_pools);p_->card_meta=std::move(card_meta);p_->direct_control_before=std::move(before);p_->direct_control_fixture=std::move(fixture_control);p_->direct_control_mask=mask;}
    }catch(const std::exception& e){p_->fail(e.what());}
}
void NativeTunnelRun::start_full_fixture(const std::filesystem::path& exe,const TunnelOptions& plan,const std::filesystem::path& log,bool owned_vless_tls,bool traffic_fixture,std::optional<Url> fixture_control){
    try{
        wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||!plan.interface_name.starts_with("ContourLabFull-")||!log.is_absolute())throw std::runtime_error("Full fixture diagnostics require disposable CI");
        if(plan.system_common_dns||!tunnel_card_pools(plan).empty()||!tunnel_bridge_profiles(plan).empty()||std::any_of(plan.smart_dns.begin(),plan.smart_dns.end(),[](const auto& p){return smart_dns_uses_bridge(p);})){if(owned_vless_tls)throw std::runtime_error("Owned VLESS trust fixture requires native direct configuration");start_common(exe,plan,true,log,{},std::move(fixture_control));return;}
        Winsock w;std::vector<RouteTrafficGroup> traffic;auto cfg=tunnel_config(plan,traffic_fixture?&traffic:nullptr);MetricsConfigWipe wipe_config{cfg};auto metrics=prepare_route_metrics(cfg,std::move(traffic));if(traffic_fixture&&!metrics)throw std::runtime_error("Owned traffic metrics binding unavailable");cfg["log"]["loglevel"]=traffic_fixture?"warning":"debug";
        if(owned_vless_tls){
            // This option is never exposed by the ordinary authenticated route host or profile importer.
            // Pinned Xray v26.12.22 uses its bundled CA set by default for TLS outbounds.
            // Trust only the generated disposable fixture CA for the one exact loopback VLESS outbound;
            // ordinary TLS hostname and signature verification remain enabled.
            wchar_t hosted[32]{};if(GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",hosted,32)!=13||std::wstring(hosted)!=L"github-hosted"||log.filename()!=L"xray.log"||!log.parent_path().filename().wstring().starts_with(L"contour-smart-dns-split-"))throw std::runtime_error("Owned VLESS CA requires hosted local fixture");
            const auto ca=log.parent_path()/L"cert.pem";std::error_code ec;const auto bytes=std::filesystem::file_size(ca,ec);if(ec||!bytes||bytes>16384||!std::filesystem::is_regular_file(ca,ec)||ec)throw std::runtime_error("Owned fixture CA missing");
            unsigned found=0;for(auto& out:cfg.at("outbounds"))if(out.value("protocol",std::string{})=="vless"){
                auto& settings=out.at("settings");auto& stream=out.at("streamSettings");auto& tls=stream.at("tlsSettings");
                if(settings.value("address",std::string{})!="127.0.0.1"||stream.value("security",std::string{})!="tls"||tls.value("serverName",std::string{})!="127.0.0.1")throw std::runtime_error("Owned VLESS trust can only bind exact loopback TLS");
                tls["disableSystemRoot"]=true;tls["certificates"]=Json::array({Json{{"certificateFile",utf8(ca.wstring())},{"usage","verify"}}});++found;
            }
            if(found!=1)throw std::runtime_error("Owned VLESS fixture requires exactly one native TLS outbound");
        }
        p_->launch(exe,cfg,plan.interface_name,plan.guid,{Prefix::parse("0.0.0.0/0"),Prefix::parse("::/0")},{Prefix::parse(plan.gateway4),Prefix::parse(plan.gateway6)},true,log);wipe_metrics_config(cfg);if(p_->phase==TunnelRunPhase::starting&&traffic_fixture&&!p_->metrics.install(p_->process.h,p_->pid,std::move(metrics)))throw std::runtime_error("Owned traffic metrics process binding failed");
    }catch(const std::exception& e){p_->fail(e.what());}
}
void NativeTunnelRun::start_fixture(const std::filesystem::path& exe,const TunnelFixture& f){
    try{
        Winsock w;
        if(!f.name.starts_with("ContourLab-")||f.name.size()>32||!std::all_of(f.name.begin(),f.name.end(),[](unsigned char c){return std::isalnum(c)||c=='-';})||!f.tcp_port||!f.udp_port)throw std::runtime_error("Invalid isolated fixture");
        // Strict lab prefix, never accept a global network/default route.
        auto a6=Prefix::parse(f.gateway6),r6=Prefix::parse(f.host6+"/128");
        const std::array<unsigned char,6> base{0xfd,0x89,0x43,0x4f,0x4e,0x54};
        const auto* a=a6.address.Ipv6.sin6_addr.u.Byte;const auto* r=r6.address.Ipv6.sin6_addr.u.Byte;
        if(a6.address.si_family!=AF_INET6||r6.address.si_family!=AF_INET6||a6.length!=126||!std::equal(base.begin(),base.end(),a)||std::memcmp(a,r,15)!=0||a[15]!=1||r[15]!=2)throw std::runtime_error("Invalid fixture IPv6 range");
        auto path=normalize_process_route_path(f.client_path);
        const std::string prefix4="198.18.15.2/32",prefix6=f.host6+"/128",gateway4="198.18.15.1/30";
        Json cfg={{"log",{{"loglevel","warning"}}},{"inbounds",Json::array({Json{{"tag","lab"},{"protocol","tun"},{"settings",{{"name",f.name},{"guid",f.guid},{"desc","Contour CI lab only"},{"mtu",1500},{"gateway",Json::array({gateway4,f.gateway6})},{"autoSystemRoutingTable",Json::array({prefix4,prefix6})},{"autoOutboundsInterface",""}}}}})},
            {"outbounds",Json::array({Json{{"tag","deny"},{"protocol","blackhole"}},Json{{"tag","fixture"},{"protocol","freedom"},{"settings",{{"redirect","127.0.0.1:"+std::to_string(f.tcp_port)}}}},Json{{"tag","udp-fixture"},{"protocol","freedom"},{"settings",{{"redirect","127.0.0.1:"+std::to_string(f.udp_port)}}}}})},
            {"routing",{{"domainStrategy","AsIs"},{"rules",Json::array({Json{{"type","field"},{"inboundTag",Json::array({"lab"})},{"network","udp"},{"process",Json::array({path})},{"outboundTag","udp-fixture"}},Json{{"type","field"},{"inboundTag",Json::array({"lab"})},{"network","tcp"},{"process",Json::array({path})},{"outboundTag","fixture"}},Json{{"type","field"},{"inboundTag",Json::array({"lab"})},{"outboundTag","deny"}}})}}}};
        p_->launch(exe,cfg,f.name,f.guid,{Prefix::parse(prefix4),r6},{Prefix::parse(gateway4),a6},false);
    }catch(const std::exception& e){p_->fail(e.what());}
}
TunnelRunPhase NativeTunnelRun::poll(std::stop_token stop){
    auto& p=*p_;if(p.phase!=TunnelRunPhase::starting&&p.phase!=TunnelRunPhase::ready)return p.phase;
    try{Winsock w;for(auto& dns:p.dns_bridges)if(dns->poll()!=GatewayPhase::listening){p.fail("Owned protected DNS bridge disconnected; tunnel stopped");return p.phase;}for(auto& pool:p.card_pools)if(pool->poll()!=GatewayPhase::listening){p.fail("Owned card rotation pool disconnected; tunnel stopped");return p.phase;}if(p.bridge&&p.bridge->poll()!=GatewayPhase::listening){p.fail("Owned alternate core disconnected; tunnel stopped");return p.phase;}if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){DWORD code=0;GetExitCodeProcess(p.process.h,&code);p.fail("Tunnel process exited: "+std::to_string(code));return p.phase;}
        p.notify("interface-route-dns-wfp-readiness");if(p.readiness()){
            if(p.phase==TunnelRunPhase::starting&&p.direct_control_before){p.notify("ordinary-https-after");
                const auto after=p.direct_control_fixture?probe_route_connectivity_fixture({*p.direct_control_fixture,*p.direct_control_fixture,*p.direct_control_fixture},p.direct_control_mask,stop):probe_route_connectivity(p.direct_control_mask,stop);
                if(!route_connectivity_retained(*p.direct_control_before,after)){
                    const auto before=*p.direct_control_before;if(stop.stop_requested()){p.fail("Route start cancelled during ordinary HTTPS control");return p.phase;}
                    p.notify("ordinary-https-numeric-peer-diagnostic");const auto pinned=p.direct_control_fixture?RouteConnectivity{}:probe_route_connectivity_pinned(before,p.direct_control_mask,stop);
                    p.fail("Ordinary HTTPS connectivity lost after Smart DNS; before: "+route_connectivity_detail(before)+"; after: "+route_connectivity_detail(after)+"; numeric-peer TLS diagnostic only: "+route_connectivity_detail(pinned)+"; automatic rollback");
                    return p.phase;
                }
                p.direct_control_before.reset();p.direct_control_fixture.reset();p.direct_control_mask=0;
            }
            p.phase=TunnelRunPhase::ready;p.metrics.ready();
            if(p.full&&p.physical_guard.available()){
                const auto now=GetTickCount64();if(now>=p.physical_next_ms){p.physical_next_ms=now+1000;p.physical_state=p.physical_guard.observe(read_physical_route_network(p.physical_guid),now);if(p.physical_state==PhysicalDriftState::changed){p.fail("Observed physical egress or DNS changed/lost; owned tunnel stopped for baseline verification");return p.phase;}}
                if(p.physical_state==PhysicalDriftState::suspect)p.notify("physical-egress-recheck");
            }
        }
        else if(p.phase==TunnelRunPhase::ready||std::chrono::steady_clock::now()>p.deadline)p.fail(p.readiness_issue.empty()?"Tunnel readiness not confirmed":p.readiness_issue);
    }catch(const std::exception& e){p.fail(e.what());}return p.phase;
}
}
