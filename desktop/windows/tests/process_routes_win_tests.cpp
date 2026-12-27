#include "contour/process_routes_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <set>
using namespace contour;

namespace {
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
}
int main(){try{
    std::wstring own(32768,L'\0');DWORD n=GetModuleFileNameW(nullptr,own.data(),static_cast<DWORD>(own.size()));if(!n||n>=own.size())throw std::runtime_error("Test path");own.resize(n);
    auto canonical=canonical_executable(own);if(canonical.find('\\')!=std::string::npos||!canonical.ends_with(".exe"))throw std::runtime_error("Noncanonical process path");
    bool listed=false;for(const auto& p:running_executables())if(p.path==canonical&&p.instances>0)listed=true;
    if(!listed)throw std::runtime_error("Actual test process not found by canonical executable");
    for(auto path:{std::filesystem::path(L"relative.exe"),std::filesystem::path(own+L".missing"),std::filesystem::path(own).parent_path()}){
        bool rejected=false;try{(void)canonical_executable(path);}catch(...){rejected=true;}if(!rejected)throw std::runtime_error("Invalid path accepted");
    }
    browser_inventory_test(own);
    std::cout<<"PASS real Windows process inventory, canonical local EXE and rejected invalid paths\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
