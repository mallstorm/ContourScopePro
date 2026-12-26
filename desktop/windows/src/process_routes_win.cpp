#include "contour/process_routes_win.hpp"
#include "contour/tunnel_plan.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <stdexcept>
#include <map>
namespace contour {
namespace {
struct Handle {HANDLE h=INVALID_HANDLE_VALUE;explicit Handle(HANDLE x):h(x){}~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}bool valid()const{return h&&h!=INVALID_HANDLE_VALUE;}};
std::wstring lower(const std::wstring& text){auto size=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr,0);if(!size)return text;std::wstring out(static_cast<std::size_t>(size),0);if(!LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,text.data(),static_cast<int>(text.size()),out.data(),size,nullptr,nullptr,0))return text;return out;}
}
std::string canonical_executable(const std::filesystem::path& path){
    if(!path.is_absolute())throw std::invalid_argument("Выберите абсолютный путь EXE");
    Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file.valid())throw std::runtime_error("EXE недоступен");
    BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))throw std::invalid_argument("Это не исполняемый файл");
    std::wstring canonical(32768,L'\0');DWORD count=GetFinalPathNameByHandleW(file.h,canonical.data(),static_cast<DWORD>(canonical.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!count||count>=canonical.size())throw std::runtime_error("Не определён реальный путь EXE");canonical.resize(count);
    if(canonical.starts_with(L"\\\\?\\UNC\\")||!canonical.starts_with(L"\\\\?\\"))throw std::invalid_argument("Удалённый или нестандартный путь EXE");
    canonical.erase(0,4);
    if(canonical.size()<4||canonical[1]!=L':'||canonical[2]!=L'\\')throw std::invalid_argument("Требуется локальный DOS-путь");
    auto volume=canonical.substr(0,3);UINT type=GetDriveTypeW(volume.c_str());
    if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)throw std::invalid_argument("EXE находится не на локальном накопителе");
    DWORD binary=0;if(!GetBinaryTypeW(canonical.c_str(),&binary)||(binary!=SCS_32BIT_BINARY&&binary!=SCS_64BIT_BINARY))throw std::invalid_argument("Файл не является 32/64-битным Windows EXE");
    return normalize_process_route_path(utf8(canonical));
}
std::vector<RunningExecutable> running_executables(){
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot.valid())throw std::runtime_error("Не удалось получить список процессов");
    PROCESSENTRY32W entry{sizeof(entry)};std::map<std::wstring,RunningExecutable> unique;
    if(!Process32FirstW(snapshot.h,&entry))return {};
    do{
        if(entry.th32ProcessID==0||entry.th32ProcessID==4)continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID));if(!process.valid())continue;
        std::wstring path(32768,L'\0');DWORD size=static_cast<DWORD>(path.size());
        if(!QueryFullProcessImageNameW(process.h,0,path.data(),&size)||!size)continue;path.resize(size);
        try{
            auto canonical=canonical_executable(std::filesystem::path(path));auto key=lower(wide(canonical));
            auto [it,added]=unique.try_emplace(key,RunningExecutable{utf8(entry.szExeFile),canonical,0});++it->second.instances;
        }catch(const std::exception&){/* protected, missing, unsupported or inaccessible images are not guessed */}
    }while(Process32NextW(snapshot.h,&entry));
    std::vector<RunningExecutable> out;out.reserve(unique.size());for(auto& [key,entry]:unique)out.push_back(std::move(entry));
    std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return lower(wide(a.name))<lower(wide(b.name));});return out;
}
}
