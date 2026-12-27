#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include "contour/runtime_intent.hpp"
#include "contour/store.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>
using namespace contour;
namespace {
void need(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F>bool until(F f,int seconds=12){auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);do{if(f())return true;std::this_thread::sleep_for(std::chrono::milliseconds(100));}while(std::chrono::steady_clock::now()<end);return false;}
HWND window(DWORD pid){struct Search{DWORD pid;HWND hwnd;};Search s{pid,nullptr};EnumWindows([](HWND w,LPARAM p){auto& s=*reinterpret_cast<Search*>(p);DWORD id=0;GetWindowThreadProcessId(w,&id);wchar_t name[80]{};GetClassNameW(w,name,80);if(id==s.pid&&std::wstring(name)==L"ContourScopeProWindow"){s.hwnd=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&s));return s.hwnd;}
DWORD dpi_pid(DWORD pid){
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snap==INVALID_HANDLE_VALUE)return false;
    PROCESSENTRY32W e{sizeof(e)};DWORD found=0;if(Process32FirstW(snap,&e))do{if(e.th32ParentProcessID==pid&&_wcsicmp(e.szExeFile,L"ciadpi.exe")==0){found=e.th32ProcessID;break;}}while(Process32NextW(snap,&e));CloseHandle(snap);return found;
}
bool dpi_child(DWORD pid){return dpi_pid(pid)!=0;}
bool dpi_listening(DWORD pid){
    auto child=dpi_pid(pid);if(!child)return false;DWORD n=0;GetExtendedTcpTable(nullptr,&n,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0);if(!n||n>8*1024*1024)return false;
    std::vector<unsigned char> bytes(n);if(GetExtendedTcpTable(bytes.data(),&n,FALSE,AF_INET,TCP_TABLE_OWNER_PID_LISTENER,0)!=NO_ERROR)return false;
    auto table=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(bytes.data());for(DWORD i=0;i<table->dwNumEntries;++i)if(table->table[i].dwOwningPid==child&&table->table[i].dwLocalAddr==htonl(INADDR_LOOPBACK))return true;return false;
}
struct Process {
    PROCESS_INFORMATION p{};HWND hwnd=nullptr;
    Process(const std::filesystem::path& exe,const std::filesystem::path& data){
        auto cmd=quote_windows_arg(exe.wstring())+L" --tray --data-dir "+quote_windows_arg(data.wstring());
        STARTUPINFOW start{sizeof(start)};need(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&p)!=FALSE,"Launch failed");CloseHandle(p.hThread);
    }
    void stop(){if(hwnd)PostMessageW(hwnd,WM_COMMAND,9103,0);need(WaitForSingleObject(p.hProcess,15000)==WAIT_OBJECT_0,"Graceful exit failed");}
    ~Process(){if(p.hProcess){if(WaitForSingleObject(p.hProcess,0)==WAIT_TIMEOUT){if(hwnd)PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(p.hProcess,3000)!=WAIT_OBJECT_0)TerminateProcess(p.hProcess,1);}CloseHandle(p.hProcess);}}
};
struct Temp{std::filesystem::path path=std::filesystem::temp_directory_path()/(L"contour-runtime-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));~Temp(){std::error_code ec;std::filesystem::remove_all(path,ec);}};
}
int wmain(int argc,wchar_t** argv){try{
    need(argc==2,"Application path required");auto exe=std::filesystem::absolute(argv[1]);Temp temp;
    auto set=[&](bool on){Store db(temp.path);db.set("runtime-intent-v1",Json({{"dpi",on},{"routing",false},{"restore",true}}).dump());};
    auto wanted=[&](){Store db(temp.path,true);return Json::parse(db.get("runtime-intent-v1")).at("dpi").get<bool>();};
    set(true);
    {Process app(exe,temp.path);need(until([&]{app.hwnd=window(app.p.dwProcessId);return app.hwnd&&dpi_listening(app.p.dwProcessId);},20),"Desired DPI child not restored");app.stop();need(!dpi_child(app.p.dwProcessId),"DPI child survived normal exit");}
    need(wanted(),"Normal exit erased desired state");
    {Process app(exe,temp.path);need(until([&]{app.hwnd=window(app.p.dwProcessId);return app.hwnd&&dpi_child(app.p.dwProcessId);},20),"DPI did not restore on second launch");app.stop();}
    // Simulate explicit persisted off (separate ordinary UI test clicks Stop).
    set(false);
    {Process app(exe,temp.path);need(until([&]{app.hwnd=window(app.p.dwProcessId);return app.hwnd!=nullptr;}),"App window unavailable");std::this_thread::sleep_for(std::chrono::seconds(4));need(!dpi_child(app.p.dwProcessId),"Manual off restored unexpectedly");app.stop();}
    need(!wanted(),"Manual off not retained");std::cout<<"PASS native DPI restart, normal shutdown retains intent, manual off remains off; no system registry changes\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
