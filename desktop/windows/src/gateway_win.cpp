#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include "contour/gateway_win.hpp"
#include <chrono>
#include <stdexcept>
#include <vector>
#include <array>
#include <algorithm>
namespace contour {
namespace {
struct Handle {HANDLE h=nullptr;~Handle(){close();}void close(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}HANDLE take(){auto x=h;h=nullptr;return x;}};
struct Socket {SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
struct Winsock {Winsock(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock initialization failed");}~Winsock(){WSACleanup();}};
std::string random_password(){std::array<unsigned char,24> b{};if(BCryptGenRandom(nullptr,b.data(),static_cast<ULONG>(b.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Random generator failed");std::string s;for(auto x:b){s+="0123456789abcdef"[x>>4];s+="0123456789abcdef"[x&15];}return s;}
unsigned short free_port(){Winsock w;Socket s;s.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.s==INVALID_SOCKET)throw std::runtime_error("Loopback socket failed");BOOL exclusive=TRUE;setsockopt(s.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive));sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(s.s,reinterpret_cast<sockaddr*>(&a),sizeof(a)))throw std::runtime_error("Loopback bind failed");int n=sizeof(a);if(getsockname(s.s,reinterpret_cast<sockaddr*>(&a),&n))throw std::runtime_error("Loopback port failed");return ntohs(a.sin_port);}
bool listener_owned(unsigned short port,DWORD pid){
    DWORD size=0;GetExtendedTcpTable(nullptr,&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!size||size>8*1024*1024)return false;
    std::vector<unsigned char> buffer(size);if(GetExtendedTcpTable(buffer.data(),&size,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return false;
    auto t=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(buffer.data());
    for(DWORD i=0;i<t->dwNumEntries;++i){const auto& r=t->table[i];if(r.dwOwningPid==pid&&ntohs(static_cast<unsigned short>(r.dwLocalPort))==port&&r.dwLocalAddr==htonl(INADDR_LOOPBACK))return true;}return false;
}
bool verify(HANDLE file,const std::string& expected="ae822a90c80378365c4656b6606b3f226d36aa7cd4c1255c37fb8f031fcab3eb"){
    BCRYPT_ALG_HANDLE alg{};BCRYPT_HASH_HANDLE hash{};DWORD bytes=0,n=0;bool ok=false;
    std::array<unsigned char,32> digest{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&bytes),sizeof(bytes),&n,0)>=0&&bytes<=1024*1024){
        std::vector<unsigned char> object(bytes);
        if(BCryptCreateHash(alg,&hash,object.data(),bytes,nullptr,0,0)>=0){
            std::vector<unsigned char> buffer(65536);DWORD read=0;ok=true;std::uint64_t total=0;
            for(;;){if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&read,nullptr)){ok=false;break;}if(!read)break;total+=read;if(total>128*1024*1024||BCryptHashData(hash,buffer.data(),read,0)<0){ok=false;break;}}
            if(ok)ok=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
            BCryptDestroyHash(hash);hash=nullptr;
        }
    }
    if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);if(!ok)return false;
    std::string actual;for(auto x:digest){actual+="0123456789abcdef"[x>>4];actual+="0123456789abcdef"[x&15];}
    return actual==expected;
}
struct Attributes {
    LPPROC_THREAD_ATTRIBUTE_LIST p=nullptr;bool ready=false;
    Attributes(){SIZE_T n=0;InitializeProcThreadAttributeList(nullptr,1,0,&n);p=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(),0,n));if(!p)throw std::runtime_error("Process attribute memory");if(!InitializeProcThreadAttributeList(p,1,0,&n)){HeapFree(GetProcessHeap(),0,p);p=nullptr;throw std::runtime_error("Process attribute initialization");}ready=true;}
    ~Attributes(){if(p){if(ready)DeleteProcThreadAttributeList(p);HeapFree(GetProcessHeap(),0,p);}}
};
}
struct NativeGateway::Impl {
    Handle process,job;DWORD pid=0;unsigned short port=0;std::string user,pass,error;
    GatewayPhase phase=GatewayPhase::off;std::chrono::steady_clock::time_point deadline;
    void stop() noexcept {if(job.h)TerminateJobObject(job.h,0);if(process.h)WaitForSingleObject(process.h,1000);process.close();job.close();pid=0;port=0;user.clear();if(!pass.empty())SecureZeroMemory(pass.data(),pass.size());pass.clear();phase=GatewayPhase::off;error.clear();}
    void fail(const std::string& message){stop();phase=GatewayPhase::error;error=message;}
};
NativeGateway::NativeGateway():p_(std::make_unique<Impl>()){}
NativeGateway::~NativeGateway(){stop();}
void NativeGateway::stop() noexcept {p_->stop();}
void NativeGateway::start(const std::filesystem::path& exe,const GatewayProfile& profile,GatewayIngress ingress){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute())throw std::runtime_error("Bundled core path invalid");
        Handle checked;checked.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked.h==INVALID_HANDLE_VALUE||!verify(checked.h))throw std::runtime_error("Xray 26.12.22 missing or SHA-256 mismatch");
        p.port=free_port();p.user="contour";p.pass=random_password();auto config=gateway_config(profile,p.port,p.user,p.pass,ingress).dump();
        if(config.size()>16384)throw std::runtime_error("Proxy config exceeds limit");
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};Handle input,writer,nul;
        if(!CreatePipe(&input.h,&writer.h,&security,65536)||!SetHandleInformation(writer.h,HANDLE_FLAG_INHERIT,0))throw std::runtime_error("Config pipe failed");
        nul.h=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);if(nul.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Core output handle failed");
        p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("Job Object failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("Job configuration failed");
        Attributes attributes;HANDLE allowed[]={input.h,nul.h};
        if(!UpdateProcThreadAttribute(attributes.p,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowed,sizeof(allowed),nullptr,nullptr))throw std::runtime_error("Child handle list failed");
        STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;start.StartupInfo.hStdInput=input.h;start.StartupInfo.hStdOutput=nul.h;start.StartupInfo.hStdError=nul.h;start.lpAttributeList=attributes.p;
        PROCESS_INFORMATION proc{};std::wstring command=L"\""+exe.wstring()+L"\" run -config stdin:";
        if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,exe.parent_path().c_str(),&start.StartupInfo,&proc))throw std::runtime_error("Xray process launch failed");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("Cannot supervise Xray process");}
        input.close();DWORD written=0;const BOOL sent=WriteFile(writer.h,config.data(),static_cast<DWORD>(config.size()),&written,nullptr);SecureZeroMemory(config.data(),config.size());writer.close();
        if(!sent||written!=config.size()||ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("Core config delivery failed");
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    }catch(const std::exception& e){p.fail(e.what());}
}
GatewayPhase NativeGateway::poll(){auto& p=*p_;if(p.phase==GatewayPhase::starting||p.phase==GatewayPhase::listening){
    if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("Xray process exited");return p.phase;}
    if(listener_owned(p.port,p.pid))p.phase=GatewayPhase::listening;
    else if(p.phase==GatewayPhase::listening||std::chrono::steady_clock::now()>p.deadline)p.fail("Xray loopback listener not confirmed");
    }return p.phase;}
unsigned short NativeGateway::port()const{return p_->port;}
std::string NativeGateway::user()const{return p_->user;}
std::string NativeGateway::password()const{return p_->pass;}
std::string NativeGateway::error()const{return p_->error;}
namespace {
bool socks_ready(unsigned short port,DWORD pid){
    if(!listener_owned(port,pid))return false;
    Winsock w;Socket s;s.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.s==INVALID_SOCKET)return false;
    DWORD ms=150;setsockopt(s.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));
    setsockopt(s.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms));
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
    if(connect(s.s,reinterpret_cast<const sockaddr*>(&a),sizeof(a))!=0)return false;
    const char hello[]={5,1,0};
    if(send(s.s,hello,3,0)!=3)return false;
    char response[2]{};int got=0;
    while(got<2){int count=recv(s.s,response+got,2-got,0);if(count<=0)return false;got+=count;}
    return response[0]==5&&response[1]==0&&listener_owned(port,pid);
}
}
struct NativeDpi::Impl {
    Handle process,job;DWORD pid=0;unsigned short port=0;
    GatewayPhase phase=GatewayPhase::off;std::string error;std::chrono::steady_clock::time_point deadline;
    void stop() noexcept {
        if(job.h)TerminateJobObject(job.h,0);
        if(process.h)WaitForSingleObject(process.h,1500);
        process.close();job.close();pid=0;port=0;phase=GatewayPhase::off;error.clear();
    }
    void fail(const std::string& message){stop();phase=GatewayPhase::error;error=message;}
};
NativeDpi::NativeDpi():p_(std::make_unique<Impl>()){}
NativeDpi::~NativeDpi(){stop();}
void NativeDpi::stop() noexcept {p_->stop();}
void NativeDpi::start(const std::filesystem::path& exe){
    stop();auto& p=*p_;
    try{
        if(!exe.is_absolute())throw std::runtime_error("Bundled DPI path invalid");
        Handle checked;checked.h=CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(checked.h==INVALID_HANDLE_VALUE||!verify(checked.h,"eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4"))
            throw std::runtime_error("ByeDPI 0.17.3 missing or SHA-256 mismatch");
        p.port=free_port();
        p.job.h=CreateJobObjectW(nullptr,nullptr);if(!p.job.h)throw std::runtime_error("DPI job creation failed");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(p.job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))throw std::runtime_error("DPI supervision failed");
        // A fixed verified strategy only. No arbitrary command line or public listener.
        std::wstring command=L"\""+exe.wstring()+L"\" --ip 127.0.0.1 --port "+std::to_wstring(p.port)+L" --split 1";
        STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION proc{};
        if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,exe.parent_path().c_str(),&start,&proc))
            throw std::runtime_error("DPI process launch failed");
        p.process.h=proc.hProcess;p.pid=proc.dwProcessId;Handle thread;thread.h=proc.hThread;
        if(!AssignProcessToJobObject(p.job.h,p.process.h)){TerminateProcess(p.process.h,1);throw std::runtime_error("DPI supervision failed");}
        if(ResumeThread(thread.h)==static_cast<DWORD>(-1))throw std::runtime_error("DPI resume failed");
        p.phase=GatewayPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    }catch(const std::exception& e){p.fail(e.what());}
}
GatewayPhase NativeDpi::poll(){
    auto& p=*p_;if(p.phase!=GatewayPhase::starting&&p.phase!=GatewayPhase::listening)return p.phase;
    try{
        if(WaitForSingleObject(p.process.h,0)!=WAIT_TIMEOUT){p.fail("DPI process exited");return p.phase;}
        if(p.phase==GatewayPhase::starting){
            if(socks_ready(p.port,p.pid))p.phase=GatewayPhase::listening;
            else if(std::chrono::steady_clock::now()>p.deadline)p.fail("DPI SOCKS5 handshake not confirmed");
        }else if(!listener_owned(p.port,p.pid))p.fail("DPI listener lost");
    }catch(const std::exception& e){p.fail(e.what());}
    return p.phase;
}
unsigned short NativeDpi::port()const{return p_->port;}
std::string NativeDpi::error()const{return p_->error;}
std::filesystem::path bundled_dpi(){return bundled_xray().parent_path().parent_path()/L"dpi"/L"ciadpi.exe";}
std::filesystem::path bundled_xray(){std::vector<wchar_t> p(32768);auto n=GetModuleFileNameW(nullptr,p.data(),static_cast<DWORD>(p.size()));if(!n||n>=p.size())throw std::runtime_error("Application path unavailable");return std::filesystem::path(std::wstring(p.data(),n)).parent_path()/L"Modules"/L"xray"/L"xray.exe";}
}
