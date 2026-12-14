#include "contour/ui.hpp"
#include <shellapi.h>
#include <string>
#include <vector>
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count=0;auto** args=CommandLineToArgvW(GetCommandLineW(),&count);
    std::vector<wchar_t> path(32768);
    auto n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(n==0||n>=path.size()){if(args)LocalFree(args);return 2;}
    std::filesystem::path directory=std::filesystem::path(std::wstring(path.data(),n)).parent_path()/L"Data";
    for(int i=1;i<count;++i) {
        if(std::wstring(args[i])==L"--data-dir"&&i+1<count) {
            directory=args[++i];
            if(!directory.is_absolute()){LocalFree(args);MessageBoxW(nullptr,L"Каталог данных должен быть абсолютным.",L"Contour",MB_ICONERROR);return 2;}
        } else {LocalFree(args);MessageBoxW(nullptr,L"Неизвестный параметр запуска.",L"Contour",MB_ICONERROR);return 2;}
    }
    if(args)LocalFree(args);
    return contour::run_ui(instance,show,directory);
}
