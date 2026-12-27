#pragma once
// Observations for controlled Windows CI only. No process or path is logged.
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "contour/domain.hpp"
struct MemoryChild {
    HANDLE handle=nullptr;
    explicit MemoryChild(HANDLE h):handle(h){}
    ~MemoryChild(){if(handle)CloseHandle(handle);}
    MemoryChild(const MemoryChild&)=delete;MemoryChild& operator=(const MemoryChild&)=delete;
};
inline MemoryChild memory_owned_child(DWORD parent,const std::filesystem::path& file){
    const auto expected=std::filesystem::weakly_canonical(file).wstring();
    HANDLE list=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(list==INVALID_HANDLE_VALUE)throw std::runtime_error("Memory process inventory unavailable");
    MemoryChild snapshot(list);
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    HANDLE selected=nullptr;
    if(Process32FirstW(list,&entry))do{
        if(entry.th32ParentProcessID!=parent||_wcsicmp(entry.szExeFile,file.filename().c_str())!=0)continue;
        HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|SYNCHRONIZE,FALSE,entry.th32ProcessID);
        if(!process)continue;MemoryChild candidate(process);
        std::vector<wchar_t> name(32768);DWORD n=static_cast<DWORD>(name.size());
        if(!QueryFullProcessImageNameW(process,0,name.data(),&n)||!n)continue;
        if(_wcsicmp(std::filesystem::weakly_canonical(std::filesystem::path(std::wstring(name.data(),n))).c_str(),expected.c_str())!=0)continue;
        if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT)continue;
        if(selected){CloseHandle(selected);throw std::runtime_error("Memory measurement child ambiguous");}
        selected=process;candidate.handle=nullptr;
    }while(Process32NextW(list,&entry));
    if(!selected)throw std::runtime_error("Owned memory measurement child not found");
    return MemoryChild(selected);
}
inline contour::Json memory_sample(HANDLE process){
    PROCESS_MEMORY_COUNTERS_EX counters{};counters.cb=sizeof(counters);
    if(!process||WaitForSingleObject(process,0)!=WAIT_TIMEOUT||!GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters)))throw std::runtime_error("Process memory measurement unavailable");
    return {{"working_set_bytes",static_cast<std::uint64_t>(counters.WorkingSetSize)},{"private_commit_bytes",static_cast<std::uint64_t>(counters.PrivateUsage)},{"peak_working_set_bytes",static_cast<std::uint64_t>(counters.PeakWorkingSetSize)}};
}
inline void save_memory_receipt(const std::filesystem::path& path,const contour::Json& report){
    std::ofstream out(path,std::ios::binary);out<<report.dump(2);if(!out)throw std::runtime_error("Resource memory receipt write failed");
}
