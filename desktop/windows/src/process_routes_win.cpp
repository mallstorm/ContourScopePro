#include "contour/process_routes_win.hpp"
#include "contour/tunnel_plan.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <set>
#include <optional>
#include <cwctype>
#include <array>
#include <charconv>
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
namespace {
struct Key{HKEY h=nullptr;~Key(){if(h)RegCloseKey(h);}Key()=default;Key(const Key&)=delete;Key& operator=(const Key&)=delete;};
std::optional<std::wstring> registry_text(HKEY root,const std::wstring& path,REGSAM view,const wchar_t* value=nullptr){
    Key key;if(RegOpenKeyExW(root,path.c_str(),0,KEY_QUERY_VALUE|view,&key.h)!=ERROR_SUCCESS)return {};
    DWORD kind=0,bytes=0;
    if(RegQueryValueExW(key.h,value,nullptr,&kind,nullptr,&bytes)!=ERROR_SUCCESS||(kind!=REG_SZ&&kind!=REG_EXPAND_SZ)||bytes<sizeof(wchar_t)||bytes>65536||bytes%sizeof(wchar_t))return {};
    std::wstring text(bytes/sizeof(wchar_t),L'\0');
    if(RegQueryValueExW(key.h,value,nullptr,&kind,reinterpret_cast<BYTE*>(text.data()),&bytes)!=ERROR_SUCCESS||(kind!=REG_SZ&&kind!=REG_EXPAND_SZ)||bytes%sizeof(wchar_t))return {};
    text.resize(bytes/sizeof(wchar_t));while(!text.empty()&&text.back()==L'\0')text.pop_back();
    if(text.empty()||text.find(L'\0')!=std::wstring::npos)return {};
    if(kind==REG_EXPAND_SZ){
        auto n=ExpandEnvironmentStringsW(text.c_str(),nullptr,0);if(!n||n>32768)return {};
        std::wstring expanded(n,L'\0');if(ExpandEnvironmentStringsW(text.c_str(),expanded.data(),n)!=n)return {};expanded.resize(n-1);text=std::move(expanded);
    }
    return text;
}
std::wstring trim_w(std::wstring s){
    while(!s.empty()&&iswspace(s.front()))s.erase(s.begin());
    while(!s.empty()&&iswspace(s.back()))s.pop_back();return s;
}
std::optional<std::filesystem::path> executable_command(std::wstring command){
    command=trim_w(std::move(command));if(command.empty()||command.size()>32767)return {};
    std::wstring candidate;
    if(command.front()==L'"'){
        const auto end=command.find(L'"',1);if(end==std::wstring::npos)return {};candidate=command.substr(1,end-1);
        if(end+1<command.size()&&!iswspace(command[end+1]))return {};
    }else{
        // App Paths often contains a literal path with spaces. Registered command lines
        // may be unquoted; locate an unambiguous .exe boundary, never execute arguments.
        auto folded=lower(command);std::size_t pos=0;
        while((pos=folded.find(L".exe",pos))!=std::wstring::npos){
            auto end=pos+4;if(end==command.size()||iswspace(command[end])){
                auto first=command.substr(0,end);
                if(!candidate.empty())break;
                candidate=std::move(first);break;
            }pos=end;
        }
    }
    if(candidate.empty()||!lower(candidate).ends_with(L".exe")||candidate.find_first_of(L"\r\n\"")!=std::wstring::npos)return {};
    std::filesystem::path path(candidate);if(!path.is_absolute())return {};return path;
}
std::wstring browser_brand(const std::filesystem::path& path){
    auto file=lower(path.filename().wstring()),full=lower(path.wstring());
    if(file==L"msedge.exe")return full.find(L"edge beta")!=std::wstring::npos?L"Microsoft Edge Beta":full.find(L"edge dev")!=std::wstring::npos?L"Microsoft Edge Dev":full.find(L"edge sxs")!=std::wstring::npos?L"Microsoft Edge Canary":L"Microsoft Edge";
    if(file==L"chrome.exe"){
        if(full.find(L"chromium")!=std::wstring::npos)return L"Chromium";
        if(full.find(L"chrome beta")!=std::wstring::npos)return L"Google Chrome Beta";
        if(full.find(L"chrome dev")!=std::wstring::npos)return L"Google Chrome Dev";
        if(full.find(L"chrome sxs")!=std::wstring::npos)return L"Google Chrome Canary";
        return L"Google Chrome";
    }
    if(file==L"firefox.exe")return full.find(L"developer edition")!=std::wstring::npos?L"Firefox Developer Edition":L"Mozilla Firefox";
    if(file==L"brave.exe")return L"Brave";
    if(file==L"vivaldi.exe")return L"Vivaldi";
    if(file==L"browser.exe"&&full.find(L"yandex")!=std::wstring::npos)return L"Яндекс Браузер";
    if(file==L"opera.exe")return full.find(L"opera gx")!=std::wstring::npos?L"Opera GX":L"Opera";
    if(file==L"waterfox.exe")return L"Waterfox";
    if(file==L"librewolf.exe")return L"LibreWolf";
    if(file==L"chromium.exe")return L"Chromium";
    if(file==L"palemoon.exe")return L"Pale Moon";
    if(file==L"seamonkey.exe")return L"SeaMonkey";
    if(file==L"arc.exe")return L"Arc";
    return {};
}
bool unselectable_launcher(const std::wstring& file){
    for(const auto* name:{L"launcher.exe",L"update.exe",L"setup.exe",L"installer.exe",L"cmd.exe",L"powershell.exe",L"pwsh.exe",L"wscript.exe",L"cscript.exe",L"rundll32.exe",L"explorer.exe",L"msiexec.exe",L"applicationframehost.exe",L"msedgewebview2.exe"})
        if(file==name)return true;
    return false;
}
std::optional<std::vector<unsigned>> version_dir(const std::wstring& input){
    if(input.empty()||input.size()>48)return {};
    std::vector<unsigned> parts;unsigned num=0,digits=0;
    for(wchar_t ch:input){
        if(ch==L'.'){if(!digits||parts.size()>=3)return {};parts.push_back(num);num=digits=0;continue;}
        if(ch<L'0'||ch>L'9'||digits>=8)return {};num=num*10+static_cast<unsigned>(ch-L'0');++digits;
    }
    if(!digits||parts.empty())return {};parts.push_back(num);return parts;
}
bool local_candidate(const std::filesystem::path& path){
    const auto raw=path.wstring();if(raw.size()<3||raw[1]!=L':'||(raw[2]!=L'\\'&&raw[2]!=L'/')||!path.is_absolute())return false;
    std::wstring volume{raw[0],L':',L'\\'};auto kind=GetDriveTypeW(volume.c_str());return kind==DRIVE_FIXED||kind==DRIVE_REMOVABLE;
}
struct Discovery{
    std::map<std::wstring,InstalledBrowser> rows;
    void add(const std::filesystem::path& raw,const std::wstring& source,std::wstring registered={},bool allow_registered=false){
        if(rows.size()>=256||!local_candidate(raw))return;
        try{
            auto file=lower(raw.filename().wstring());if(unselectable_launcher(file))return;
            auto canonical=canonical_executable(raw);auto actual=std::filesystem::path(wide(canonical));auto actual_file=lower(actual.filename().wstring());
            if(unselectable_launcher(actual_file)||!actual_file.ends_with(L".exe"))return;
            auto brand=browser_brand(actual);
            if(brand.empty()&&allow_registered){
                registered=trim_w(std::move(registered));
                if(registered.empty()||registered.front()==L'@'||registered.size()>100||std::any_of(registered.begin(),registered.end(),[](wchar_t c){return c<32||c==127;}))registered=actual.filename().wstring();
                brand=registered+L" (зарегистрирован)";
            }
            if(brand.empty())return;
            const auto key=lower(wide(canonical));
            rows.try_emplace(key,InstalledBrowser{utf8(brand),canonical,utf8(source)});
        }catch(const std::exception&){/* inaccessible or invalid images are not presented */}
    }
    void opera(const std::filesystem::path& directory,const std::wstring& source){
        if(!local_candidate(directory))return;
        add(directory/L"opera.exe",source);
        // Opera may register launcher.exe; actual browser resides in a versioned child.
        std::error_code ec;std::optional<std::vector<unsigned>> newest;std::filesystem::path best;unsigned seen=0;
        for(std::filesystem::directory_iterator it(directory,std::filesystem::directory_options::skip_permission_denied,ec),end;!ec&&it!=end&&seen<96;it.increment(ec),++seen){
            auto version=version_dir(it->path().filename().wstring());if(!version)continue;
            auto candidate=it->path()/L"opera.exe";std::error_code status;
            if(!std::filesystem::is_regular_file(candidate,status)||status)continue;
            if(!newest||*version>*newest){newest=std::move(version);best=std::move(candidate);}
        }
        if(!best.empty())add(best,source);
    }
    void registered(const std::wstring& command,const std::wstring& source,const std::wstring& name,bool allow_registered){
        auto path=executable_command(command);if(!path)return;
        auto file=lower(path->filename().wstring()),full=lower(path->wstring());
        if(file==L"launcher.exe"&&full.find(L"opera")!=std::wstring::npos){opera(path->parent_path(),source);return;}
        add(*path,source,name,allow_registered);
    }
    void registry(HKEY root,const std::wstring& prefix,REGSAM view){
        const auto apps=prefix+L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\";
        for(const auto* exe:{L"msedge.exe",L"chrome.exe",L"firefox.exe",L"brave.exe",L"vivaldi.exe",L"browser.exe",L"opera.exe",L"waterfox.exe",L"librewolf.exe",L"chromium.exe",L"palemoon.exe",L"seamonkey.exe",L"arc.exe"})
            if(auto value=registry_text(root,apps+exe,view))registered(*value,L"App Paths",L"",false);
        const auto clients=prefix+L"Software\\Clients\\StartMenuInternet";
        Key key;if(RegOpenKeyExW(root,clients.c_str(),0,KEY_ENUMERATE_SUB_KEYS|view,&key.h)!=ERROR_SUCCESS)return;
        for(DWORD i=0;i<128;++i){
            std::array<wchar_t,512> name{};DWORD size=static_cast<DWORD>(name.size());
            const auto rc=RegEnumKeyExW(key.h,i,name.data(),&size,nullptr,nullptr,nullptr,nullptr);if(rc==ERROR_NO_MORE_ITEMS)break;if(rc!=ERROR_SUCCESS)continue;
            const std::wstring sub(name.data(),size);
            auto command=registry_text(root,clients+L"\\"+sub+L"\\shell\\open\\command",view);if(!command)continue;
            auto title=registry_text(root,clients+L"\\"+sub,view);registered(*command,L"Регистрация браузера",title.value_or(sub),true);
        }
    }
    void known_root(const std::filesystem::path& root){
        if(root.empty()||!local_candidate(root))return;
        for(const auto* path:{L"Microsoft\\Edge\\Application\\msedge.exe",L"Microsoft\\Edge Beta\\Application\\msedge.exe",L"Microsoft\\Edge Dev\\Application\\msedge.exe",L"Microsoft\\Edge SxS\\Application\\msedge.exe",
            L"Google\\Chrome\\Application\\chrome.exe",L"Google\\Chrome Beta\\Application\\chrome.exe",L"Google\\Chrome Dev\\Application\\chrome.exe",L"Google\\Chrome SxS\\Application\\chrome.exe",
            L"Mozilla Firefox\\firefox.exe",L"Firefox Developer Edition\\firefox.exe",L"BraveSoftware\\Brave-Browser\\Application\\brave.exe",L"BraveSoftware\\Brave-Browser-Beta\\Application\\brave.exe",
            L"Vivaldi\\Application\\vivaldi.exe",L"Yandex\\YandexBrowser\\Application\\browser.exe",L"Chromium\\Application\\chrome.exe",L"Waterfox\\waterfox.exe",L"LibreWolf\\librewolf.exe",L"Pale Moon\\palemoon.exe",L"SeaMonkey\\seamonkey.exe"})add(root/path,L"Папка установки");
        opera(root/L"Opera",L"Папка установки");opera(root/L"Opera GX",L"Папка установки");
    }
    std::vector<InstalledBrowser> result(){
        std::vector<InstalledBrowser> out;out.reserve(rows.size());for(auto& [key,row]:rows)out.push_back(std::move(row));
        std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){auto an=lower(wide(a.name)),bn=lower(wide(b.name));if(an!=bn)return an<bn;return lower(wide(a.path))<lower(wide(b.path));});
        return out;
    }
};
std::filesystem::path known_folder(REFKNOWNFOLDERID id){
    PWSTR raw=nullptr;auto hr=SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&raw);
    std::filesystem::path result;if(SUCCEEDED(hr)&&raw)result=raw;if(raw)CoTaskMemFree(raw);return result;
}
}
std::vector<InstalledBrowser> installed_browsers(){
    Discovery d;
    for(HKEY root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})for(REGSAM view:{static_cast<REGSAM>(KEY_WOW64_64KEY),static_cast<REGSAM>(KEY_WOW64_32KEY)})d.registry(root,L"",view);
    std::set<std::wstring> roots;
    for(const auto& folder:{FOLDERID_ProgramFiles,FOLDERID_ProgramFilesX86,FOLDERID_LocalAppData,FOLDERID_ProgramData}){
        auto root=known_folder(folder);if(root.empty())continue;
        if(roots.insert(lower(root.wstring())).second)d.known_root(root);
        if(IsEqualGUID(folder,FOLDERID_LocalAppData))d.known_root(root/L"Programs");
    }
    try{for(const auto& process:running_executables())d.add(std::filesystem::path(wide(process.path)),L"Запущен");}catch(const std::exception&){}
    return d.result();
}
std::vector<InstalledBrowser> installed_browsers_fixture(const std::filesystem::path& root,const std::wstring& registry_root){
    if(!registry_root.starts_with(L"Software\\ContourScopePro\\BrowserDiscoveryTest-")||registry_root.find(L'\\',std::wstring(L"Software\\ContourScopePro\\BrowserDiscoveryTest-").size())!=std::wstring::npos)throw std::invalid_argument("Invalid browser discovery fixture");
    Discovery d;d.registry(HKEY_CURRENT_USER,registry_root+L"\\",KEY_WOW64_64KEY);d.known_root(root);return d.result();
}

}
