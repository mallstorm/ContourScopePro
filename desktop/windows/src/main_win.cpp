#include "contour/ui.hpp"
#include <shellapi.h>
#include <string>
#include <stdexcept>
#include <vector>
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    // The embedded manifest already selects PerMonitorV2, with a DPI-aware fallback on older Windows.
    int count=0;auto** args=CommandLineToArgvW(GetCommandLineW(),&count);
    std::vector<wchar_t> path(32768);
    auto n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(n==0||n>=path.size()){if(args)LocalFree(args);return 2;}
    std::filesystem::path directory=std::filesystem::path(std::wstring(path.data(),n)).parent_path()/L"Data";
    for(int i=1;i<count;++i) {
        if(std::wstring(args[i])==L"--tray"){show=SW_HIDE;}
        else if(std::wstring(args[i])==L"--data-dir"&&i+1<count) {
            directory=args[++i];
            if(!directory.is_absolute()){LocalFree(args);MessageBoxW(nullptr,L"Каталог данных должен быть абсолютным.",L"Contour",MB_ICONERROR);return 2;}
        } else {LocalFree(args);MessageBoxW(nullptr,L"Неизвестный параметр запуска.",L"Contour",MB_ICONERROR);return 2;}
    }
    if(args)LocalFree(args);
    try{
        auto identity=std::filesystem::path(std::wstring(path.data(),n)).lexically_normal().wstring();
        if(!identity.empty())CharLowerBuffW(identity.data(),static_cast<DWORD>(identity.size()));
        unsigned long long hash=14695981039346656037ull;for(auto ch:identity){hash^=static_cast<unsigned short>(ch);hash*=1099511628211ull;}
        auto mutex_name=L"Local\\ContourScopePro-"+std::to_wstring(hash);
        HANDLE single=CreateMutexW(nullptr,FALSE,mutex_name.c_str());auto error=GetLastError();
        if(!single)throw std::runtime_error("Не удалось проверить запущенный экземпляр");
        struct Close {HANDLE h;~Close(){CloseHandle(h);}} close{single};
        if(error==ERROR_ALREADY_EXISTS){if(show!=SW_HIDE){
            const UINT message=RegisterWindowMessageW(L"ContourScopePro.ShowExisting.v1");struct Match{std::wstring identity;HWND window=nullptr;DWORD pid=0;};Match match{identity};
            for(int attempt=0;message&&attempt<20&&!match.window;++attempt){EnumWindows([](HWND w,LPARAM data)->BOOL{auto* match=reinterpret_cast<Match*>(data);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)!=L"ContourScopeProWindow")return TRUE;DWORD pid=0;GetWindowThreadProcessId(w,&pid);HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return TRUE;std::wstring actual(32768,L'\0');DWORD n=static_cast<DWORD>(actual.size());const bool ok=QueryFullProcessImageNameW(process,0,actual.data(),&n)!=FALSE;CloseHandle(process);if(!ok)return TRUE;actual.resize(n);actual=std::filesystem::path(actual).lexically_normal().wstring();if(!actual.empty())CharLowerBuffW(actual.data(),static_cast<DWORD>(actual.size()));if(actual==match->identity){match->window=w;match->pid=pid;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&match));if(!match.window)Sleep(100);}
            if(match.window&&message){AllowSetForegroundWindow(match.pid);PostMessageW(match.window,message,0,0);}else MessageBoxW(nullptr,L"Эта копия Контура уже запущена. Используйте значок в трее.",L"Контур",MB_OK);
        }return 0;}
        return contour::run_ui(instance,show,directory);
    }catch(...){MessageBoxW(nullptr,L"Не удалось запустить Контур.",L"Контур",MB_ICONERROR);return 2;}
}
