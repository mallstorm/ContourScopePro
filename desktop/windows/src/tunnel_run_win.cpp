#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <fwpmu.h>
#include <wintrust.h>
#include <softpub.h>
#include <objbase.h>
#include "contour/tunnel_run_win.hpp"
#include "contour/gateway_win.hpp"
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
struct NativeTunnelRun::Impl {
    Handle process,job;DWORD pid=0;GUID guid{};std::wstring name;std::unique_ptr<NativeGateway> bridge;std::vector<std::unique_ptr<NativeGateway>> card_pools;std::vector<CardPoolTelemetry> card_meta;
    std::vector<Prefix> routes,addresses,dns_addresses;std::vector<std::string> baseline;std::set<std::wstring> guard_baseline;
    std::optional<RouteConnectivity> direct_control_before;unsigned direct_control_mask=0;
    bool full=false,started=false,pending_restore=false;TunnelRunPhase phase=TunnelRunPhase::off;std::string error;
    std::chrono::steady_clock::time_point deadline;
    bool readiness(){
        NET_LUID luid{};if(ConvertInterfaceGuidToLuid(&guid,&luid)!=NO_ERROR)return false;
        wchar_t alias[IF_MAX_STRING_SIZE+1]{};if(ConvertInterfaceLuidToAlias(&luid,alias,IF_MAX_STRING_SIZE+1)!=NO_ERROR||name!=alias)return false;
        for(const auto& r:routes)if(!route_exists(luid,r))return false;
        for(const auto& a:addresses)if(!address_exists(luid,a))return false;
        if(full){if(!dns_present(luid,dns_addresses.at(0),dns_addresses.at(1)))return false;
            if(!best_route(luid,Prefix::parse("198.18.100.2/32"))||!best_route(luid,Prefix::parse("2001:db8::1234/128")))return false;
            return owned_guard(guard_baseline,luid);
        }
        return default_routes()==baseline&&xray_sublayers()==guard_baseline;
    }
    bool stop() noexcept{
        direct_control_before.reset();direct_control_mask=0;
        if(!started&&!pending_restore){process.close();job.close();bridge.reset();card_pools.clear();card_meta.clear();phase=TunnelRunPhase::off;return true;}
        bool graceful=true;
        if(process.h&&WaitForSingleObject(process.h,0)==WAIT_TIMEOUT){
            graceful=GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT,pid)!=FALSE&&WaitForSingleObject(process.h,10000)==WAIT_OBJECT_0;
            if(!graceful&&job.h){TerminateJobObject(job.h,1);WaitForSingleObject(process.h,1500);}
        }
        process.close();job.close();bridge.reset();card_pools.clear();card_meta.clear();pid=0;started=false;
        bool restored=false;
        try{
            auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            do{
                NET_LUID luid{};restored=ConvertInterfaceGuidToLuid(&guid,&luid)!=NO_ERROR&&default_routes()==baseline&&xray_sublayers()==guard_baseline;
                if(restored)break;std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }while(std::chrono::steady_clock::now()<until);
        }catch(...){restored=false;}
        pending_restore=!restored;phase=graceful&&restored?TunnelRunPhase::off:TunnelRunPhase::error;
        if(phase==TunnelRunPhase::error)error=restored?"Tunnel ended without graceful acknowledgement; baseline restored":"Tunnel stop: interface, route or WFP baseline not confirmed";
        else error.clear();return phase==TunnelRunPhase::off;
    }
    void fail(const std::string& message){bool restored=stop();phase=TunnelRunPhase::error;error=restored?message:message+"; "+error;}
    void launch(const std::filesystem::path& exe,const Json& config,const std::string& name_value,const std::string& guid_value,std::vector<Prefix> expected_routes,std::vector<Prefix> expected_addresses,bool full_mode,const std::filesystem::path& diagnostic_log={}){
        if(!stop())throw std::runtime_error("Previous tunnel baseline not restored");
        try{
            if(auto compatibility=native_modern_core_error(native_windows_version());!compatibility.empty())throw std::runtime_error(compatibility);
            Winsock winsock;
            if(!exe.is_absolute()||!elevated()||!GetConsoleCP())throw std::runtime_error("Tunnel requires an explicitly elevated console host");
            name=std::wstring(name_value.begin(),name_value.end());guid=parse_guid(guid_value);
            NET_LUID existing{};if(ConvertInterfaceGuidToLuid(&guid,&existing)==NO_ERROR||ConvertInterfaceAliasToLuid(name.c_str(),&existing)==NO_ERROR)throw std::runtime_error("Tunnel identity already exists");
            routes=std::move(expected_routes);addresses=std::move(expected_addresses);full=full_mode;dns_addresses.clear();
            if(full){auto dns=config.at("inbounds").at(0).at("settings").at("dns");if(dns.size()!=2)throw std::runtime_error("Expected two TUN DNS peers");dns_addresses.push_back(Prefix::parse(dns.at(0).get<std::string>()+"/32"));dns_addresses.push_back(Prefix::parse(dns.at(1).get<std::string>()+"/128"));if(equal_addr(dns_addresses[0].address,addresses.at(0).address)||equal_addr(dns_addresses[1].address,addresses.at(1).address))throw std::runtime_error("DNS must target TUN peer addresses");}
            baseline=default_routes();guard_baseline=xray_sublayers();
            if(full&&!guard_baseline.empty())throw std::runtime_error("Another Xray WFP tunnel is running");
            Handle core,driver;core.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
            auto driver_path=exe.parent_path()/L"wintun.dll";driver.h=CreateFileW(driver_path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
            if(core.h==INVALID_HANDLE_VALUE||!verify_native_file(core.h)||driver.h==INVALID_HANDLE_VALUE||!verify_native_file(driver.h,"e5da8447dc2c320edc0fc52fa01885c103de8c118481f683643cacc3220dafce")||!signed_wintun(driver_path))throw std::runtime_error("Pinned Xray / signed Wintun verification failed");
            auto payload=config.dump();if(payload.empty()||payload.size()>512*1024)throw std::runtime_error("Tunnel config exceeds bound");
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
            started=true;pending_restore=true;input.close();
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
bool NativeTunnelRun::stop()noexcept{return p_->stop();}
std::string NativeTunnelRun::error()const{return p_->error;}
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
void NativeTunnelRun::start(const std::filesystem::path& exe,const TunnelOptions& plan){start_common(exe,plan,false,{});}
void NativeTunnelRun::start_common(const std::filesystem::path& exe,const TunnelOptions& plan,bool fixture,const std::filesystem::path& log){
    try{
        Winsock w;if(!p_->stop())throw std::runtime_error("Previous tunnel baseline not restored");
        validate_tunnel_options(plan);auto profiles=tunnel_bridge_profiles(plan);auto bound=plan;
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
                    pending.emplace(host,std::async(std::launch::async,[host]{return resolve_source_host(host);}));
                }
            }
            if(alternate)internal_paths.push_back(canonical_executable(exe.parent_path().parent_path()/L"sing-box"/L"sing-box.exe"));
            std::map<std::string,std::string> addresses;
            for(auto& [host,result]:pending){auto ips=result.get();if(ips.empty()||!numeric(ips.front()))throw std::runtime_error("Card rotation endpoint DNS lookup failed");addresses.emplace(host,ips.front());}
            for(auto& group:groups){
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
            for(auto& profile:profiles){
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
            while(bridge->poll()==GatewayPhase::starting&&std::chrono::steady_clock::now()<pool_deadline)std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if(bridge->poll()!=GatewayPhase::listening)throw std::runtime_error("Alternate core listener failed: "+bridge->error());
            std::vector<GatewayProfile> local;for(std::size_t n=0;n<profiles.size();++n)local.push_back(bridge->local_profile(n));
            bound=tunnel_bind_bridge(bound,path,local);
        }
        if(!card_pools.empty()){
            auto until=pool_deadline;
            for(;;){
                bool ready=true;for(auto& pool:card_pools){auto phase=pool->poll();if(phase==GatewayPhase::error||phase==GatewayPhase::off)throw std::runtime_error("Card rotation pool failed: "+pool->error());ready&=phase==GatewayPhase::listening;}
                if(ready)break;if(std::chrono::steady_clock::now()>=until)throw std::runtime_error("Card rotation pool startup timeout");
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            for(auto& pool:card_pools){auto binding=pool->probe_binding();if(!binding||!binding->valid())throw std::runtime_error("Card rotation pool owner not confirmed");
                resolved_local.push_back(GatewayProfile::parse("socks5://"+binding->user()+":"+binding->password()+"@127.0.0.1:"+std::to_string(binding->port())));}
            bound=tunnel_bind_card_pools(bound,resolved_local,internal_paths);
        }
        // On a selective Smart DNS route with explicit direct fallback, prove
        // ordinary connectivity before changing routes. Do not probe any host
        // covered by the user's domain policy. Fixtures never contact public sites.
        std::optional<RouteConnectivity> before;unsigned mask=0;
        if(!fixture&&plan.allow_direct_default&&plan.default_exit&&plan.default_exit->protocol=="direct"&&!plan.smart_dns.empty()){
            mask=7;const auto& hosts=route_control_hosts();
            for(unsigned i=0;i<hosts.size();++i)for(const auto& card:plan.cards)for(const auto& raw:card.domains){
                const auto domain=normalize_card_domain(raw);
                if(hosts[i]==domain||hosts[i].ends_with("."+domain))mask&=~(1u<<i);
            }
            if(!mask)throw std::runtime_error("No independent ordinary Internet control domain outside the selected cards; tunnel not started");
            before=probe_route_connectivity(mask);
            if(!route_connectivity_healthy(*before))throw std::runtime_error("Ordinary HTTPS connectivity could not be verified before Smart DNS; system routes unchanged");
        }
        auto cfg=tunnel_config(bound);if(fixture)cfg["log"]["loglevel"]="debug";p_->launch(exe,cfg,plan.interface_name,plan.guid,{Prefix::parse("0.0.0.0/0"),Prefix::parse("::/0")},{Prefix::parse(plan.gateway4),Prefix::parse(plan.gateway6)},true,log);
        if(p_->phase==TunnelRunPhase::starting){p_->bridge=std::move(bridge);p_->card_pools=std::move(card_pools);p_->card_meta=std::move(card_meta);p_->direct_control_before=std::move(before);p_->direct_control_mask=mask;}
    }catch(const std::exception& e){p_->fail(e.what());}
}
void NativeTunnelRun::start_full_fixture(const std::filesystem::path& exe,const TunnelOptions& plan,const std::filesystem::path& log){
    try{wchar_t ci[8]{};if(GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||!plan.interface_name.starts_with("ContourLabFull-")||!log.is_absolute())throw std::runtime_error("Full fixture diagnostics require disposable CI");if(!tunnel_card_pools(plan).empty()||!tunnel_bridge_profiles(plan).empty()){start_common(exe,plan,true,log);return;}Winsock w;auto cfg=tunnel_config(plan);cfg["log"]["loglevel"]="debug";p_->launch(exe,cfg,plan.interface_name,plan.guid,{Prefix::parse("0.0.0.0/0"),Prefix::parse("::/0")},{Prefix::parse(plan.gateway4),Prefix::parse(plan.gateway6)},true,log);}
    catch(const std::exception& e){p_->fail(e.what());}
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
TunnelRunPhase NativeTunnelRun::poll(){
    auto& p=*p_;if(p.phase!=TunnelRunPhase::starting&&p.phase!=TunnelRunPhase::ready)return p.phase;
    try{Winsock w;for(auto& pool:p.card_pools)if(pool->poll()!=GatewayPhase::listening){p.fail("Owned card rotation pool disconnected; tunnel stopped");return p.phase;}if(p.bridge&&p.bridge->poll()!=GatewayPhase::listening){p.fail("Owned alternate core disconnected; tunnel stopped");return p.phase;}if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){DWORD code=0;GetExitCodeProcess(p.process.h,&code);p.fail("Tunnel process exited: "+std::to_string(code));return p.phase;}
        if(p.readiness()){
            if(p.phase==TunnelRunPhase::starting&&p.direct_control_before){
                const auto after=probe_route_connectivity(p.direct_control_mask);
                if(!route_connectivity_retained(*p.direct_control_before,after)){
                    p.fail("Ordinary Internet connectivity lost after enabling Smart DNS; automatic tunnel rollback");
                    return p.phase;
                }
                p.direct_control_before.reset();p.direct_control_mask=0;
            }
            p.phase=TunnelRunPhase::ready;
        }
        else if(p.phase==TunnelRunPhase::ready||std::chrono::steady_clock::now()>p.deadline)p.fail("Tunnel interface, routes, DNS or WFP readiness not confirmed");
    }catch(const std::exception& e){p.fail(e.what());}return p.phase;
}
}
