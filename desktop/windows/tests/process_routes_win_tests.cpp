#include <winsock2.h>
#include <ws2tcpip.h>
#include "contour/process_routes_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <set>
#include <array>
#include <chrono>
#include <thread>
#include <algorithm>
using namespace contour;

namespace {

struct TestHandle{HANDLE h=nullptr;~TestHandle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
struct SocketOwner {
    std::array<SOCKET,8> sockets;bool active=false;
    SocketOwner(){sockets.fill(INVALID_SOCKET);WSADATA d{};active=WSAStartup(MAKEWORD(2,2),&d)==0;if(!active)throw std::runtime_error("Owned sockets Winsock");}
    ~SocketOwner(){for(auto s:sockets)if(s!=INVALID_SOCKET)closesocket(s);if(active)WSACleanup();}
    void pair(int family,std::size_t offset){
        sockaddr_storage storage{};int size=0;
        if(family==AF_INET){auto* a=reinterpret_cast<sockaddr_in*>(&storage);a->sin_family=AF_INET;a->sin_addr.s_addr=htonl(INADDR_LOOPBACK);size=sizeof(*a);}
        else{auto* a=reinterpret_cast<sockaddr_in6*>(&storage);a->sin6_family=AF_INET6;a->sin6_addr=in6addr_loopback;size=sizeof(*a);}
        auto* addr=reinterpret_cast<sockaddr*>(&storage);const auto original=storage;const int original_size=size;
        sockets[offset]=socket(family,SOCK_STREAM,IPPROTO_TCP);sockets[offset+1]=socket(family,SOCK_STREAM,IPPROTO_TCP);sockets[offset+3]=socket(family,SOCK_DGRAM,IPPROTO_UDP);
        if(sockets[offset]==INVALID_SOCKET||sockets[offset+1]==INVALID_SOCKET||sockets[offset+3]==INVALID_SOCKET||bind(sockets[offset],addr,size)||listen(sockets[offset],1)||getsockname(sockets[offset],addr,&size)||connect(sockets[offset+1],addr,size))throw std::runtime_error("Owned TCP loopback setup");
        sockets[offset+2]=accept(sockets[offset],nullptr,nullptr);if(sockets[offset+2]==INVALID_SOCKET||bind(sockets[offset+3],reinterpret_cast<const sockaddr*>(&original),original_size))throw std::runtime_error("Owned TCP accept / UDP bind");
    }
};
int socket_child(const char* ready_name,const char* stop_name){
    try{TestHandle ready{OpenEventW(EVENT_MODIFY_STATE,FALSE,wide(ready_name).c_str())},stop{OpenEventW(SYNCHRONIZE,FALSE,wide(stop_name).c_str())};if(!ready.h||!stop.h)return 2;
        SocketOwner owner;owner.pair(AF_INET,0);owner.pair(AF_INET6,4);if(!SetEvent(ready.h))return 3;return WaitForSingleObject(stop.h,30000)==WAIT_OBJECT_0?0:4;
    }catch(...){return 5;}
}
struct Fixture{
    std::filesystem::path root;std::wstring reg;
    Fixture(){
        wchar_t tmp[32768]{};auto n=GetTempPathW(32768,tmp);if(!n||n>=32768)throw std::runtime_error("temp path");
        const auto suffix=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
        root=std::filesystem::path(tmp)/(L"Contour browser test "+suffix);
        reg=L"Software\\ContourScopePro\\BrowserDiscoveryTest-"+suffix;
        std::filesystem::create_directories(root);
    }
    ~Fixture(){RegDeleteTreeW(HKEY_CURRENT_USER,reg.c_str());std::error_code ec;std::filesystem::remove_all(root,ec);}
    std::filesystem::path executable(const std::wstring& own,const std::wstring& relative){
        auto path=root/relative;std::filesystem::create_directories(path.parent_path());std::filesystem::copy_file(own,path);return path;
    }
    void write(const std::wstring& relative,const std::wstring& value,DWORD type=REG_SZ){
        HKEY key=nullptr;const auto path=reg+L"\\"+relative;
        if(RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,nullptr,REG_OPTION_VOLATILE,KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&key,nullptr)!=ERROR_SUCCESS)throw std::runtime_error("fixture registry key");
        auto rc=RegSetValueExW(key,nullptr,0,type,reinterpret_cast<const BYTE*>(value.c_str()),static_cast<DWORD>((value.size()+1)*sizeof(wchar_t)));RegCloseKey(key);
        if(rc!=ERROR_SUCCESS)throw std::runtime_error("fixture registry write");
    }
};
void browser_inventory_test(const std::wstring& own){
    Fixture f;
    auto edge=f.executable(own,L"Microsoft\\Edge\\Application\\msedge.exe");
    auto chrome=f.executable(own,L"Custom Chrome\\chrome.exe");
    auto firefox=f.executable(own,L"Another Firefox\\firefox.exe");
    auto opera_old=f.executable(own,L"Opera\\123.1.2\\opera.exe");
    auto opera_new=f.executable(own,L"Opera\\124.0.1\\opera.exe");
    auto custom=f.executable(own,L"Special Browser\\custom.exe");
    auto bad=f.executable(own,L"Bad browser\\cmd.exe");
    auto invalid=f.root/L"not-a-pe.exe";{std::ofstream o(invalid);o<<"not an exe";}
    constexpr auto apps=L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\";
    constexpr auto clients=L"Software\\Clients\\StartMenuInternet\\";
    f.write(std::wstring(apps)+L"msedge.exe",edge.wstring());
    f.write(std::wstring(apps)+L"chrome.exe",chrome.wstring()); // unquoted spaces
    f.write(std::wstring(clients)+L"Mozilla\\shell\\open\\command",L"\""+firefox.wstring()+L"\" -new-window \"%1\"");
    f.write(std::wstring(clients)+L"Special",L"Special Browser");
    f.write(std::wstring(clients)+L"Special\\shell\\open\\command",L"\""+custom.wstring()+L"\" \"%1\"");
    f.write(std::wstring(clients)+L"Bad\\shell\\open\\command",L"\""+bad.wstring()+L"\" /c something");
    f.write(std::wstring(clients)+L"Invalid\\shell\\open\\command",invalid.wstring());
    f.write(std::wstring(clients)+L"Missing\\shell\\open\\command",(f.root/L"missing.exe").wstring());
    auto rows=installed_browsers_fixture(f.root,f.reg);
    std::set<std::string> paths;for(const auto& row:rows){
        if(row.name.empty()||row.source.empty()||!paths.insert(row.path).second)throw std::runtime_error("Invalid/duplicate browser row");
    }
    const std::set<std::string> expected={canonical_executable(edge),canonical_executable(chrome),canonical_executable(firefox),canonical_executable(opera_new),canonical_executable(custom)};
    if(paths!=expected)throw std::runtime_error("Installed browser fixture discovery mismatch: "+std::to_string(paths.size()));
    if(paths.contains(canonical_executable(opera_old))||paths.contains(canonical_executable(bad)))throw std::runtime_error("Obsolete Opera / command interpreter accepted");
    // Read real native registrations and paths (not a mock); absence is permitted on a server.
    auto actual=installed_browsers();std::set<std::string> unique;
    for(const auto& row:actual)if(row.name.empty()||row.path!=canonical_executable(std::filesystem::path(wide(row.path)))||!unique.insert(row.path).second)throw std::runtime_error("Real installed browser returned an invalid/duplicate path");
    std::cout<<"PASS native installed browser inventory: isolated registered and filesystem fixture, actual candidates "<<actual.size()<<"\n";
}

void owned_socket_inventory_test(const std::wstring& own){
    Fixture f;const auto basename=std::filesystem::path(own).filename().wstring();auto copy=f.executable(own,L"socket child/"+basename),absent=f.executable(own,L"same name absent/"+basename);
    const auto parent=canonical_executable(own),child=canonical_executable(copy),other=canonical_executable(absent);
    NativeAppSocketMonitor monitor;monitor.select({parent,child,child,other});
    auto read_row=[](const AppSocketSnapshot& sample,const std::string& path)->std::optional<AppSocketRow>{for(const auto& row:sample.rows)if(row.path==path&&row.instances&&row.tcp_established&&row.udp_bound)return row;return {};};
    auto wait=[&](auto predicate){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);do{auto sample=monitor.snapshot();if(predicate(sample))return sample;std::this_thread::sleep_for(std::chrono::milliseconds(100));}while(std::chrono::steady_clock::now()<deadline);throw std::runtime_error("Owned socket observations not confirmed");};
    auto baseline=wait([&](const auto& sample){auto p=read_row(sample,parent),c=read_row(sample,child),o=read_row(sample,other);return sample.rows.size()==3&&p&&p->instances==1&&c&&c->instances==0&&c->tcp_established==0&&c->udp_bound==0&&o&&o->instances==0;});
    const auto parent_before=*read_row(baseline,parent);
    const auto suffix=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());const auto ready_name=L"Local\\ContourSocketsReady-"+suffix,stop_name=L"Local\\ContourSocketsStop-"+suffix;
    TestHandle ready{CreateEventW(nullptr,TRUE,FALSE,ready_name.c_str())},stop{CreateEventW(nullptr,TRUE,FALSE,stop_name.c_str())};
    if(!ready.h||!stop.h)throw std::runtime_error("Owned socket events");
    struct Child{HANDLE process=nullptr;HANDLE stop=nullptr;~Child(){if(process){SetEvent(stop);if(WaitForSingleObject(process,5000)!=WAIT_OBJECT_0){TerminateProcess(process,1);WaitForSingleObject(process,5000);}CloseHandle(process);}}} owned;
    auto image=std::filesystem::path(wide(child));image.make_preferred();std::wstring command=L"\""+image.wstring()+L"\" --socket-child \""+ready_name+L"\" \""+stop_name+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};if(!CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))throw std::runtime_error("Owned socket child start");owned.process=pi.hProcess;owned.stop=stop.h;CloseHandle(pi.hThread);
    HANDLE waits[]={ready.h,owned.process};if(WaitForMultipleObjects(2,waits,FALSE,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Owned IPv4/IPv6 socket child not ready");
    auto observed=wait([&](const auto& sample){auto p=read_row(sample,parent),c=read_row(sample,child),o=read_row(sample,other);return sample.rows.size()==3&&p&&p->instances==parent_before.instances&&p->tcp_established==parent_before.tcp_established&&p->udp_bound==parent_before.udp_bound&&c&&c->instances==1&&c->tcp_established==4&&c->udp_bound==2&&o&&o->instances==0&&o->tcp_established==0&&o->udp_bound==0;});
    (void)observed;
    SetEvent(stop.h);if(WaitForSingleObject(owned.process,5000)!=WAIT_OBJECT_0)throw std::runtime_error("Owned socket child stop");DWORD code=0;if(!GetExitCodeProcess(owned.process,&code)||code!=0)throw std::runtime_error("Owned socket child failed");
    wait([&](const auto& sample){auto row=read_row(sample,child);return row&&row->instances==0&&row->tcp_established==0&&row->udp_bound==0;});
    monitor.select({other});{auto immediate=monitor.snapshot();if(immediate.tick&&(immediate.rows.size()!=1||immediate.rows[0].path!=other))throw std::runtime_error("Old socket generation survived selection");}
    auto final=wait([&](const auto& sample){auto row=read_row(sample,other);return sample.rows.size()==1&&row&&row->instances==0;});(void)final;monitor.select({});if(monitor.snapshot().tick)throw std::runtime_error("Socket snapshot survived cancellation");
    std::cout<<"PASS actual owned same-name distinct EXE, IPv4+IPv6 TCP Established=4, UDP bound=2, no other attribution, process exit and generation cancel\n";
}

}
int main(int argc,char** argv){if(argc==4&&std::string(argv[1])=="--socket-child")return socket_child(argv[2],argv[3]);try{
    std::wstring own(32768,L'\0');DWORD n=GetModuleFileNameW(nullptr,own.data(),static_cast<DWORD>(own.size()));if(!n||n>=own.size())throw std::runtime_error("Test path");own.resize(n);
    auto canonical=canonical_executable(own);if(canonical.find('\\')!=std::string::npos||!canonical.ends_with(".exe"))throw std::runtime_error("Noncanonical process path");
    bool listed=false;for(const auto& p:running_executables())if(p.path==canonical&&p.instances>0)listed=true;
    if(!listed)throw std::runtime_error("Actual test process not found by canonical executable");
    for(auto path:{std::filesystem::path(L"relative.exe"),std::filesystem::path(own+L".missing"),std::filesystem::path(own).parent_path()}){
        bool rejected=false;try{(void)canonical_executable(path);}catch(...){rejected=true;}if(!rejected)throw std::runtime_error("Invalid path accepted");
    }
    browser_inventory_test(own);owned_socket_inventory_test(own);
    std::cout<<"PASS real Windows process inventory, canonical local EXE and rejected invalid paths\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
