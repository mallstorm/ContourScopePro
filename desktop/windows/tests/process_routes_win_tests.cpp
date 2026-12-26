#include "contour/process_routes_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){try{
    std::wstring own(32768,L'\0');DWORD n=GetModuleFileNameW(nullptr,own.data(),static_cast<DWORD>(own.size()));if(!n||n>=own.size())throw std::runtime_error("Test path");own.resize(n);
    auto canonical=canonical_executable(own);if(canonical.find('\\')!=std::string::npos||!canonical.ends_with(".exe"))throw std::runtime_error("Noncanonical process path");
    bool listed=false;for(const auto& p:running_executables())if(p.path==canonical&&p.instances>0)listed=true;
    if(!listed)throw std::runtime_error("Actual test process not found by canonical executable");
    for(auto path:{std::filesystem::path(L"relative.exe"),std::filesystem::path(own+L".missing"),std::filesystem::path(own).parent_path()}){
        bool rejected=false;try{(void)canonical_executable(path);}catch(...){rejected=true;}if(!rejected)throw std::runtime_error("Invalid path accepted");
    }
    std::cout<<"PASS real Windows process inventory, canonical local EXE and rejected invalid paths\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
