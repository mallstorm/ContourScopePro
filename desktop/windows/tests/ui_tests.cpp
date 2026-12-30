#include <array>
#include <cmath>
#include <atomic>
#include <mutex>
#include <map>
#include <thread>
#include <climits>
#include "contour/runtime_intent.hpp"
#include "loopback.hpp"
#include "resource_memory.hpp"
#include "contour/store.hpp"
#include "contour/dns_provider_mark.hpp"
#include <set>
#include "contour/browser_history_win.hpp"
#include "contour/protected_settings.hpp"
#include "contour/site_watch.hpp"
#include "contour/platform.hpp"
#include "contour/routing_cards_win.hpp"
#include "contour/gateway_win.hpp"
#include "contour/process_routes_win.hpp"
#include "contour/scanner_rating_win.hpp"
#include "contour/subscription_win.hpp"
#include "media_fixture.hpp"
#include <commdlg.h>
#include <commctrl.h>
#include <dlgs.h>
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <ole2.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <wincodec.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <sstream>
#include <vector>
#include <functional>
#include <algorithm>
#include <cstdio>
#include <cstdint>
template<class T>struct Ptr {
    T* p=nullptr;~Ptr(){if(p)p->Release();}T* operator->()const{return p;}T** put(){if(p){p->Release();p=nullptr;}return &p;}
    Ptr()=default;Ptr(const Ptr&)=delete;Ptr& operator=(const Ptr&)=delete;
};
void check(HRESULT hr,const char* label){if(FAILED(hr))throw std::runtime_error(std::string(label)+" HRESULT "+std::to_string(static_cast<unsigned>(hr)));}
HWND child(HWND parent,int id){struct Context{int id;HWND result;};Context c{id,nullptr};EnumChildWindows(parent,[](HWND w,LPARAM p){auto* c=reinterpret_cast<Context*>(p);if(GetDlgCtrlID(w)==c->id){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));return c.result;}
HWND window_for(DWORD pid,bool visible=true){struct C{DWORD pid;HWND result;bool visible;};C c{pid,nullptr,visible};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&(!c->visible||IsWindowVisible(w))&&GetWindow(w,GW_OWNER)==nullptr&&std::wstring(cls)==L"ContourScopeProWindow"){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));return c.result;}
std::atomic<DWORD> hidden_watch_pid=0;std::atomic<bool> hidden_watch_shown=false;
struct HiddenStartWatch{
    HWINEVENTHOOK hook{};
    HiddenStartWatch(){hidden_watch_pid=0;hidden_watch_shown=false;hook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,[](HWINEVENTHOOK,DWORD,HWND w,LONG object,LONG child,DWORD,DWORD){if(!w||object!=OBJID_WINDOW||child!=CHILDID_SELF)return;DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==hidden_watch_pid.load()&&std::wstring(cls)==L"ContourScopeProWindow")hidden_watch_shown=true;},0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);if(!hook)throw std::runtime_error("Cannot observe hidden-start window show events");}
    void pump(){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
    ~HiddenStartWatch(){if(hook)UnhookWinEvent(hook);hidden_watch_pid=0;}
};
struct StartupRegistryFixture{
    bool allowed=false;static constexpr const wchar_t* key=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";static constexpr const wchar_t* value=L"ContourScopePro";
    static std::optional<std::wstring> read(){
        // UI is deliberately mutating this value while the test polls. A legal
        // deletion between size/read is absence, not an I/O failure.
        for(int attempt=0;attempt<4;++attempt){
            DWORD bytes=0;auto rc=RegGetValueW(HKEY_CURRENT_USER,key,value,RRF_RT_REG_SZ,nullptr,nullptr,&bytes);
            if(rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND)return {};
            if(rc!=ERROR_SUCCESS||bytes<sizeof(wchar_t)||bytes>32768)throw std::runtime_error("Could not read owned startup registration: "+std::to_string(rc));
            std::wstring s((bytes+sizeof(wchar_t)-1)/sizeof(wchar_t),L'\0');
            rc=RegGetValueW(HKEY_CURRENT_USER,key,value,RRF_RT_REG_SZ,nullptr,s.data(),&bytes);
            if(rc==ERROR_FILE_NOT_FOUND)return {};
            if(rc==ERROR_MORE_DATA)continue;
            if(rc!=ERROR_SUCCESS)throw std::runtime_error("Startup registration read failed: "+std::to_string(rc));
            while(!s.empty()&&s.back()==L'\0')s.pop_back();return s;
        }
        throw std::runtime_error("Startup registration changed size during four consecutive reads");
    }
    StartupRegistryFixture(){wchar_t flag[12]{};allowed=GetEnvironmentVariableW(L"GITHUB_ACTIONS",flag,12)&&std::wstring(flag)==L"true";if(allowed&&read())throw std::runtime_error("Disposable CI startup value unexpectedly already registered");}
    ~StartupRegistryFixture(){if(!allowed)return;HKEY h{};if(RegOpenKeyExW(HKEY_CURRENT_USER,key,0,KEY_SET_VALUE,&h)==ERROR_SUCCESS){RegDeleteValueW(h,value);RegCloseKey(h);}}
};
bool until(const std::function<bool()>& predicate,int seconds=10){auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);do{if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(100));}while(std::chrono::steady_clock::now()<end);return false;}
struct CiReferenceDisplay {
    DEVMODEW previous{};bool changed=false,ci=false;
    CiReferenceDisplay(){wchar_t flag[12]{};if(!GetEnvironmentVariableW(L"GITHUB_ACTIONS",flag,12)||std::wstring(flag)!=L"true")return;ci=true;
        previous.dmSize=sizeof(previous);if(!EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&previous))return;
        std::cout<<"CI display before reference "<<previous.dmPelsWidth<<"x"<<previous.dmPelsHeight<<"\n";
        if(previous.dmPelsWidth>=1586&&previous.dmPelsHeight>=1030)return;
        DEVMODEW best{};std::uint64_t best_area=UINT64_MAX;
        for(DWORD index=0;;++index){DEVMODEW mode{};mode.dmSize=sizeof(mode);if(!EnumDisplaySettingsW(nullptr,index,&mode))break;if(mode.dmPelsWidth<1586||mode.dmPelsHeight<1030||mode.dmBitsPerPel<24)continue;auto area=static_cast<std::uint64_t>(mode.dmPelsWidth)*mode.dmPelsHeight;if(area<best_area&&ChangeDisplaySettingsW(&mode,CDS_TEST)==DISP_CHANGE_SUCCESSFUL){best=mode;best_area=area;}}
        if(best_area!=UINT64_MAX&&ChangeDisplaySettingsW(&best,CDS_FULLSCREEN)==DISP_CHANGE_SUCCESSFUL){changed=true;std::this_thread::sleep_for(std::chrono::milliseconds(500));DEVMODEW actual{};actual.dmSize=sizeof(actual);if(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&actual))std::cout<<"CI display after reference "<<actual.dmPelsWidth<<"x"<<actual.dmPelsHeight<<"\n";}
        if(!changed)std::cout<<"CI display physical reference mode unavailable; actual HWND will be logged\n";
    }
    bool asus(std::ostream& receipt){if(!ci||!previous.dmPelsWidth){receipt<<"Actual ASUS display mode change not available outside disposable CI.\n";return false;}DEVMODEW best{};unsigned distance=UINT_MAX;for(DWORD index=0;;++index){DEVMODEW mode{};mode.dmSize=sizeof(mode);if(!EnumDisplaySettingsW(nullptr,index,&mode))break;if(mode.dmPelsHeight!=768||mode.dmPelsWidth<1280||mode.dmPelsWidth>1440||mode.dmBitsPerPel<24)continue;const auto d=static_cast<unsigned>(std::abs(static_cast<int>(mode.dmPelsWidth)-1336));if(d<distance&&ChangeDisplaySettingsW(&mode,CDS_TEST)==DISP_CHANGE_SUCCESSFUL){best=mode;distance=d;}}if(distance!=UINT_MAX&&ChangeDisplaySettingsW(&best,CDS_FULLSCREEN)==DISP_CHANGE_SUCCESSFUL){changed=true;std::this_thread::sleep_for(std::chrono::milliseconds(500));DEVMODEW actual{};actual.dmSize=sizeof(actual);if(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&actual)){receipt<<"ASUS maximized requested desktop 1336x768, actual supported display "<<actual.dmPelsWidth<<"x"<<actual.dmPelsHeight<<"\n";return actual.dmPelsHeight==768;}}receipt<<"ASUS-like desktop mode unavailable; actual current work area tested, not claimed exact.\n";return false;}
    bool restore(std::ostream* receipt=nullptr){if(!changed){if(receipt)*receipt<<"No display mode change to restore.\n";return true;}const auto rc=ChangeDisplaySettingsW(&previous,0);DEVMODEW actual{};actual.dmSize=sizeof(actual);const bool read=EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&actual)!=FALSE;std::ostringstream out;out<<"CI display restoration result "<<rc<<"; observed "<<(read?actual.dmPelsWidth:0)<<"x"<<(read?actual.dmPelsHeight:0)<<" expected "<<previous.dmPelsWidth<<"x"<<previous.dmPelsHeight<<"\n";std::cout<<out.str();if(receipt)*receipt<<out.str();const bool ok=rc==DISP_CHANGE_SUCCESSFUL&&read&&actual.dmPelsWidth==previous.dmPelsWidth&&actual.dmPelsHeight==previous.dmPelsHeight;if(ok)changed=false;return ok;}
    ~CiReferenceDisplay(){if(changed)restore();}
};
struct ChildProcessObservation {DWORD pid=0;std::wstring name;std::uint64_t created=0;};
std::uint64_t process_created(HANDLE process){FILETIME c{},e{},k{},u{};if(!GetProcessTimes(process,&c,&e,&k,&u))return 0;return (static_cast<std::uint64_t>(c.dwHighDateTime)<<32)|c.dwLowDateTime;}
std::vector<ChildProcessObservation> active_children(DWORD parent,std::uint64_t parent_created,std::atomic_size_t* older_entries=nullptr){
    if(!parent_created)throw std::runtime_error("Cannot identify current parent process lifetime");
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot observe processes");
    struct Close{HANDLE h;~Close(){CloseHandle(h);}}close{snapshot};PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);std::vector<ChildProcessObservation> children;
    if(!Process32FirstW(snapshot,&entry))throw std::runtime_error("Cannot enumerate processes");
    do{if(entry.th32ParentProcessID!=parent)continue;HANDLE p=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID);
        if(!p){if(GetLastError()!=ERROR_INVALID_PARAMETER)children.push_back({entry.th32ProcessID,std::wstring(entry.szExeFile)+L" (unqueryable)",0});continue;}
        const auto wait=WaitForSingleObject(p,0);const auto created=process_created(p);CloseHandle(p);if(wait==WAIT_OBJECT_0)continue;
        // A process created before this exact parent cannot be its child, even if Windows recycled the numeric PID.
        if(created&&created<parent_created){if(older_entries)++*older_entries;continue;}
        children.push_back({entry.th32ProcessID,entry.szExeFile,created});
    }while(Process32NextW(snapshot,&entry));if(GetLastError()!=ERROR_NO_MORE_FILES)throw std::runtime_error("Process enumeration incomplete");return children;
}
std::string child_observations(const std::vector<ChildProcessObservation>& children){std::string out;for(const auto& c:children){auto name=contour::utf8(c.name);if(!out.empty())out+=", ";out+=name+" pid="+std::to_string(c.pid)+" created="+std::to_string(c.created);}return out;}
void snapshot(HWND hwnd,const std::filesystem::path& path,bool visible_monitor=false) {
    const bool reference=path.filename().wstring().starts_with(L"design-");const auto expected=hwnd;
    auto repaint=[&]{if(!IsWindow(expected)||!IsWindowVisible(expected)||IsIconic(expected))throw std::runtime_error("Actual capture HWND not visible");if(!RedrawWindow(expected,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW|RDW_FRAME))throw std::runtime_error("Complete actual HWND redraw failed");using Flush=HRESULT(WINAPI*)();if(auto module=LoadLibraryW(L"dwmapi.dll")){if(auto flush=reinterpret_cast<Flush>(GetProcAddress(module,"DwmFlush"))){flush();std::this_thread::sleep_for(std::chrono::milliseconds(120));flush();}else std::this_thread::sleep_for(std::chrono::milliseconds(120));FreeLibrary(module);}else std::this_thread::sleep_for(std::chrono::milliseconds(120));};
    if(visible_monitor||reference)repaint();
    RECT window{};if(!GetWindowRect(expected,&window))throw std::runtime_error("Actual window bounds unavailable");RECT r=window;if(visible_monitor){MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi))throw std::runtime_error("Monitor bounds unavailable");r=mi.rcMonitor;}const int w=r.right-r.left,h=r.bottom-r.top;
    if(w<=0||h<=0)throw std::runtime_error("Actual capture has empty geometry");
    auto source=visible_monitor?nullptr:hwnd;auto dc=GetDC(source);auto memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,w,h);auto old=SelectObject(memory,bitmap);
    auto exact_window=[&]{RECT now{};if(!IsWindow(expected)||!GetWindowRect(expected,&now)||!EqualRect(&now,&window))throw std::runtime_error("Actual reference HWND/geometry changed during capture");};
    auto capture=[&]{exact_window();return visible_monitor?BitBlt(memory,0,0,w,h,dc,r.left,r.top,SRCCOPY|CAPTUREBLT):PrintWindow(expected,memory,2);};
    auto colors=[&]{std::vector<COLORREF> found;for(int yi=1;yi<10;++yi)for(int xi=1;xi<16;++xi){const auto pixel=GetPixel(memory,w*xi/16,h*yi/10);if(pixel!=CLR_INVALID&&std::find(found.begin(),found.end(),pixel)==found.end())found.push_back(pixel);}return found.size();};
    bool captured=capture()!=FALSE;std::size_t sampled=captured&&reference?colors():0;std::string method=visible_monitor?"monitor desktop":"PrintWindow actual HWND";
    bool dense_report=false;std::size_t dense_window_colors=0,dense_body_colors=0;
    auto sparse_report_receipt=[&]{
        if(visible_monitor||path.filename()!=L"design-expanded-diagnostics-owned-report.png"||!captured||sampled>=4)return false;
        auto viewport=FindWindowExW(expected,nullptr,L"ContourViewport",nullptr);auto report=viewport?GetDlgItem(viewport,400):nullptr;DWORD owner=0,report_owner=0;GetWindowThreadProcessId(expected,&owner);if(report)GetWindowThreadProcessId(report,&report_owner);
        RECT view{},body{};wchar_t cls[32]{};const bool located=viewport&&report&&GetWindowRect(viewport,&view)&&GetWindowRect(report,&body)&&GetClassNameW(report,cls,32);const bool full=located&&body.left>=view.left&&body.top>=view.top&&body.right<=view.right&&body.bottom<=view.bottom&&body.left>=window.left&&body.top>=window.top&&body.right<=window.right&&body.bottom<=window.bottom&&body.right-body.left>=80&&body.bottom-body.top>=80;std::cout<<"Exact sparse report native scope: located="<<located<<" same_pid="<<(owner==report_owner)<<" visible="<<(report&&IsWindowVisible(report))<<" full="<<full<<" class="<<contour::utf8(std::wstring(cls))<<" view="<<view.left<<","<<view.top<<","<<view.right<<","<<view.bottom<<" body="<<body.left<<","<<body.top<<","<<body.right<<","<<body.bottom<<"\n";if(!located||!report||!IsWindowVisible(report)||owner!=report_owner||_wcsicmp(cls,L"Edit")!=0||!full)return false;
        DWORD_PTR length=0,got=0;if(!SendMessageTimeoutW(report,WM_GETTEXTLENGTH,0,0,SMTO_ABORTIFHUNG,1000,&length)||!length||length>65536)return false;std::wstring text(length+1,L'\0');if(!SendMessageTimeoutW(report,WM_GETTEXT,length+1,reinterpret_cast<LPARAM>(text.data()),SMTO_ABORTIFHUNG,1000,&got)||!got||text.find(L"HTTP [response]")==std::wstring::npos||text.find(L"Trace [reached]")==std::wstring::npos||text.find(L"200")==std::wstring::npos)return false;
        auto dense=[&](RECT bounds){std::vector<COLORREF> found;const int dx=std::max<LONG>(1,(bounds.right-bounds.left)/200),dy=std::max<LONG>(1,(bounds.bottom-bounds.top)/160);for(int yy=bounds.top;yy<bounds.bottom;yy+=dy)for(int xx=bounds.left;xx<bounds.right;xx+=dx){auto c=GetPixel(memory,xx,yy);if(c!=CLR_INVALID&&std::find(found.begin(),found.end(),c)==found.end()){found.push_back(c);if(found.size()>=4)return found.size();}}return found.size();};
        OffsetRect(&body,-window.left,-window.top);dense_window_colors=dense({0,0,w,h});dense_body_colors=dense(body);std::cout<<"Exact owned technical report raster coarse="<<sampled<<" dense overall="<<dense_window_colors<<" dense actual Edit HWND body="<<dense_body_colors<<" rect="<<body.left<<","<<body.top<<" "<<body.right-body.left<<"x"<<body.bottom-body.top<<"\n";return dense_window_colors>=4&&dense_body_colors>=4;
    };
    bool dense_content=false;
    auto native_content_receipt=[&]{
        if(visible_monitor||!captured||sampled>=4||path.filename()==L"design-expanded-diagnostics-owned-report.png")return false;
        exact_window();HWND view=FindWindowExW(expected,nullptr,L"ContourViewport",nullptr);RECT viewport{},client{};DWORD parent_pid=0,view_pid=0;GetWindowThreadProcessId(expected,&parent_pid);if(view)GetWindowThreadProcessId(view,&view_pid);if(!view||!IsWindowVisible(view)||!parent_pid||parent_pid!=view_pid||!GetWindowRect(view,&viewport)||!GetClientRect(expected,&client))return false;MapWindowPoints(expected,nullptr,reinterpret_cast<POINT*>(&client),2);
        if(viewport.left<client.left||viewport.top<client.top||viewport.right>client.right||viewport.bottom>client.bottom||viewport.left<window.left||viewport.top<window.top||viewport.right>window.right||viewport.bottom>window.bottom||viewport.right-viewport.left<80||viewport.bottom-viewport.top<80)return false;
        auto dense=[&](RECT area){OffsetRect(&area,-window.left,-window.top);std::vector<COLORREF> found;const int dx=std::max<LONG>(1,(area.right-area.left)/200),dy=std::max<LONG>(1,(area.bottom-area.top)/160);for(int yy=area.top;yy<area.bottom;yy+=dy)for(int xx=area.left;xx<area.right;xx+=dx){const auto c=GetPixel(memory,xx,yy);if(c!=CLR_INVALID&&std::find(found.begin(),found.end(),c)==found.end()){found.push_back(c);if(found.size()>=4)return found.size();}}return found.size();};
        RECT whole=window;const auto overall=dense(whole),body_pixels=dense(viewport);if(overall<4||body_pixels<4)return false;
        Ptr<IUIAutomation> ui;if(FAILED(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(ui.put()))))return false;
        std::size_t controls=0,rendered_text_controls=0,max_control_pixels=0;
        for(HWND control=GetWindow(view,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){
            DWORD pid=0;GetWindowThreadProcessId(control,&pid);RECT box{};wchar_t cls[64]{};if(pid!=parent_pid||!IsWindowVisible(control)||!GetWindowRect(control,&box)||!GetClassNameW(control,cls,64)||box.left<viewport.left||box.top<viewport.top||box.right>viewport.right||box.bottom>viewport.bottom||box.right-box.left<18||box.bottom-box.top<12)continue;
            const bool edit=_wcsicmp(cls,L"Edit")==0;const bool label=_wcsicmp(cls,L"Static")==0||_wcsicmp(cls,L"Button")==0||_wcsicmp(cls,L"ComboBox")==0||_wcsicmp(cls,WC_LISTVIEWW)==0;if(!edit&&!label)continue;DWORD_PTR length=0,got=0;if(!SendMessageTimeoutW(control,WM_GETTEXTLENGTH,0,0,SMTO_ABORTIFHUNG,500,&length)||length<3||length>65536)continue;std::wstring actual(length+1,L'\0');if(!SendMessageTimeoutW(control,WM_GETTEXT,length+1,reinterpret_cast<LPARAM>(actual.data()),SMTO_ABORTIFHUNG,500,&got)||got<3)continue;actual.resize(std::min<std::size_t>(got,actual.size()));
            if(actual.find_first_not_of(L" \r\n\t—-·.")==std::wstring::npos)continue;
            Ptr<IUIAutomationElement> element;if(FAILED(ui->ElementFromHandle(control,element.put()))||!element.p)continue;BSTR accessible=nullptr;
            if(edit){Ptr<IUIAutomationValuePattern> value;if(FAILED(element->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())))||!value.p||FAILED(value->get_CurrentValue(&accessible)))continue;}else if(FAILED(element->get_CurrentName(&accessible)))continue;
            const std::wstring observed=accessible?accessible:L"";SysFreeString(accessible);if(observed.empty()||observed!=actual)continue;
            ++controls;const auto count=dense(box);max_control_pixels=std::max(max_control_pixels,count);if(count>=4)++rendered_text_controls;if(controls>=2&&rendered_text_controls)break;
        }
        std::cout<<"Exact native content sparse raster "<<contour::utf8(path.filename().wstring())<<" coarse="<<sampled<<" dense overall="<<overall<<" viewport="<<body_pixels<<" fully visible accessible native content controls="<<controls<<" rendered text controls >=4="<<rendered_text_controls<<" max control colors="<<max_control_pixels<<"\n";
        return controls>=2&&rendered_text_controls>=1;
    };
    if(reference){for(unsigned attempt=1;attempt<3&&(!captured||sampled<4);++attempt){std::cout<<"Reference raster retry "<<contour::utf8(path.filename().wstring())<<" exact HWND/rect "<<w<<"x"<<h<<" colors "<<sampled<<" attempt "<<attempt<<"\n";repaint();captured=capture()!=FALSE;sampled=captured?colors():0;}
        dense_report=sparse_report_receipt();if(!dense_report)dense_content=native_content_receipt();
        if(!visible_monitor&&(!captured||sampled<4)&&!dense_report&&!dense_content){
            // Desktop fallback is evidence of the same fully visible real foreground window only.
            exact_window();MONITORINFO monitor{sizeof(monitor)};bool unobscured=GetForegroundWindow()==expected&&GetMonitorInfoW(MonitorFromWindow(expected,MONITOR_DEFAULTTONEAREST),&monitor)&&window.left>=monitor.rcWork.left&&window.top>=monitor.rcWork.top&&window.right<=monitor.rcWork.right&&window.bottom<=monitor.rcWork.bottom;
            for(HWND above=GetWindow(expected,GW_HWNDPREV);unobscured&&above;above=GetWindow(above,GW_HWNDPREV))if(IsWindowVisible(above)&&!IsIconic(above)){RECT overlap{},other{};if(GetWindowRect(above,&other)&&IntersectRect(&overlap,&window,&other))unobscured=false;}
            if(unobscured){repaint();exact_window();if(GetForegroundWindow()==expected){HDC desktop=GetDC(nullptr);if(desktop){captured=BitBlt(memory,0,0,w,h,desktop,window.left,window.top,SRCCOPY|CAPTUREBLT)!=FALSE;ReleaseDC(nullptr,desktop);sampled=captured?colors():0;method="exact fully visible foreground window desktop rect";}}}if(captured&&sampled<4){dense_report=sparse_report_receipt();if(!dense_report)dense_content=native_content_receipt();}
        }
    }
    if(!captured){SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(source,dc);throw std::runtime_error("Actual window/monitor capture failed");}
    const bool failed=reference&&sampled<4&&!dense_report&&!dense_content;const auto output=failed?(path.parent_path()/(path.stem().wstring()+L"-failed.png")):path;
    if(reference){std::cout<<"Captured "<<method<<" "<<w<<"x"<<h<<" sampled colors "<<sampled<<(dense_report?" + actual dense report/body >=4":dense_content?" + actual dense native content >=4":"")<<" "<<(failed?"REJECTED":"verified")<<"\n";if(failed){RECT client{};GetClientRect(expected,&client);std::cout<<"Actual rejected HWND visible="<<IsWindowVisible(expected)<<" iconic="<<IsIconic(expected)<<" foreground="<<(GetForegroundWindow()==expected)<<" client="<<client.right<<"x"<<client.bottom<<"\n";}}
    Ptr<IWICImagingFactory> f;check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(f.put())),"WIC");
    Ptr<IWICBitmap> image;check(f->CreateBitmapFromHBITMAP(bitmap,nullptr,WICBitmapIgnoreAlpha,image.put()),"WIC bitmap");
    Ptr<IWICStream> stream;check(f->CreateStream(stream.put()),"WIC stream");check(stream->InitializeFromFilename(output.c_str(),GENERIC_WRITE),"PNG file");
    Ptr<IWICBitmapEncoder> encoder;check(f->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()),"PNG encoder");check(encoder->Initialize(stream.p,WICBitmapEncoderNoCache),"encoder init");
    Ptr<IWICBitmapFrameEncode> frame;check(encoder->CreateNewFrame(frame.put(),nullptr),"PNG frame");check(frame->Initialize(nullptr),"frame init");
    check(frame->SetSize(static_cast<UINT>(w),static_cast<UINT>(h)),"frame size");WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;check(frame->SetPixelFormat(&format),"pixel format");
    check(frame->WriteSource(image.p,nullptr),"write PNG");check(frame->Commit(),"frame commit");check(encoder->Commit(),"PNG commit");
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(source,dc);
    if(failed)throw std::runtime_error("Reference screenshot raster unexpectedly uniform: "+contour::utf8(path.filename().wstring())+" "+std::to_string(w)+"x"+std::to_string(h)+" sampled colors "+std::to_string(sampled));
}
int wmain(int argc,wchar_t** argv) {
    std::cout<<std::unitbuf;std::cerr<<std::unitbuf;
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* info)->LONG{if(info&&info->ExceptionRecord){auto record=info->ExceptionRecord;HMODULE module=nullptr;wchar_t file[260]{};if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(record->ExceptionAddress),&module))GetModuleFileNameW(module,file,260);auto address=reinterpret_cast<std::uintptr_t>(record->ExceptionAddress);auto base=reinterpret_cast<std::uintptr_t>(module);file[259]=0;char name[1024]{};WideCharToMultiByte(CP_UTF8,0,file,-1,name,1024,nullptr,nullptr);std::fprintf(stderr,"UI test exception 0x%08lX module=%s offset=0x%llX\n",static_cast<unsigned long>(record->ExceptionCode),name,static_cast<unsigned long long>(module?address-base:0));std::fflush(stderr);}return EXCEPTION_CONTINUE_SEARCH;});
    if(argc!=3&&argc!=4)return 2;
    const bool media_only=argc==4&&std::wstring(argv[3])==L"--media";
    const bool radio_only=argc==4&&std::wstring(argv[3])==L"--radio";
    const bool dish_only=argc==4&&std::wstring(argv[3])==L"--dish";
    const bool qr_only=argc==4&&std::wstring(argv[3])==L"--qr";
    const bool catalog_only=argc==4&&std::wstring(argv[3])==L"--catalog";
    const bool dbip_only=argc==4&&std::wstring(argv[3])==L"--dbip";
    if(argc==4&&!media_only&&!radio_only&&!dish_only&&!qr_only&&!catalog_only&&!dbip_only)return 2;
    PROCESS_INFORMATION process{};HWND hwnd=nullptr;
    try {
        check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM");LoopbackFixture fixture;
        auto evidence=std::filesystem::absolute(argv[2]);std::filesystem::create_directories(evidence);
        auto data=evidence/L"Data";{contour::Store explicit_config(data);explicit_config.set("zoom","1.000000");if(argc==3){contour::SourceCache source{"2026-12-29T00:00:00Z",{{"http://127.0.0.1:19001","Owned offline rating UI fixture","owned-ui"},{"http://127.0.0.1:19002","Owned offline unrated UI fixture","owned-ui"}}};contour::save_source_cache(explicit_config,source);contour::ScannerRatingScope scope{contour::scanner_observed_network(),contour::scanner_source_criteria()};if(!scope.valid())throw std::runtime_error("Owned scanner fixture current network absent");auto id=contour::profile_id(contour::GatewayProfile::parse(source.rows[0].uri));auto saved=contour::save_scanner_ratings(explicit_config,scope,{{id,42,"2026-12-29T00:00:00Z"},{id,-1,"2026-12-29T00:00:01Z"}});if(saved.saved!=2||saved.failed)throw std::runtime_error("Owned scanner history UI fixture persistence failed");}}std::wstring command=L"\""+std::wstring(argv[1])+L"\" --data-dir \""+data.wstring()+L"\"";
        STARTUPINFOW startup{sizeof(startup)};
        if(!CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("CreateProcess Contour");
        CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);
        if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("No Contour window");{contour::Store saved(data,true);if(std::abs(std::stod(saved.get("zoom"))-1.0)>.001)throw std::runtime_error("Existing explicit visual scale changed on launch");}
        if(!media_only&&!radio_only&&!dish_only&&!qr_only&&!catalog_only&&!dbip_only){
            RECT initial{};GetWindowRect(hwnd,&initial);auto dpi=GetDpiForWindow(hwnd);
            if(initial.right-initial.left>MulDiv(720,dpi,96)||initial.bottom-initial.top>MulDiv(580,dpi,96))
                throw std::runtime_error("Default tray window exceeds compact bounds");
            // Windows Server CI may lack a usable taskbar; verify the real shell registration when available.
            NOTIFYICONIDENTIFIER ident{sizeof(ident)};ident.hWnd=hwnd;ident.uID=1;RECT icon{};
            if(SUCCEEDED(Shell_NotifyIconGetRect(&ident,&icon))){
                PostMessageW(hwnd,WM_CLOSE,0,0);
                if(!until([&]{return !IsWindowVisible(hwnd)&&WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT;}))throw std::runtime_error("Close did not keep tray process alive");
                SendMessageW(hwnd,WM_APP+12,0,NIN_SELECT);SendMessageW(hwnd,WM_APP+12,0,WM_LBUTTONUP);
                if(!until([&]{return IsWindowVisible(hwnd);}))throw std::runtime_error("Tray click did not reopen");
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                SendMessageW(hwnd,WM_APP+12,0,NIN_SELECT);SendMessageW(hwnd,WM_APP+12,0,WM_LBUTTONUP);
                if(!until([&]{return !IsWindowVisible(hwnd);}))throw std::runtime_error("Second tray click did not hide");
                SendMessageW(hwnd,WM_COMMAND,9101,0);
                if(!until([&]{return IsWindowVisible(hwnd);}))throw std::runtime_error("Tray menu open did not reopen");
                std::ofstream(evidence/L"tray-entry-point.txt")<<"Tray registration observed; hide/reopen and menu messages passed. Physical click not tested.\n";
            }else std::ofstream(evidence/L"tray-entry-point.txt")<<"Shell icon rectangle unavailable; actual tray behavior requires target desktop.\n";
        }
        ShowWindow(hwnd,SW_RESTORE);SetWindowPos(hwnd,HWND_TOP,10,10,1069,650,SWP_SHOWWINDOW);SetForegroundWindow(hwnd);
        Ptr<IUIAutomation> automation;check(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.put())),"UI Automation");
        // Native controls are destroyed/recreated on window resize. Reacquire only an explicitly stale
        // provider before dispatch; never replay a successfully posted click.
        constexpr HRESULT stale_provider=static_cast<HRESULT>(0x80040201L);
        auto invoke_id=[&](int id) {
            for(int attempt=0;attempt<30;++attempt){
                auto control=child(hwnd,id);
                if(control){Ptr<IUIAutomationElement> element;auto hr=automation->ElementFromHandle(control,element.put());
                    if(SUCCEEDED(hr)&&element.p){Ptr<IUIAutomationInvokePattern> invoke;hr=element->GetCurrentPatternAs(UIA_InvokePatternId,__uuidof(IUIAutomationInvokePattern),reinterpret_cast<void**>(invoke.put()));
                        if(SUCCEEDED(hr)&&invoke.p){hr=invoke->Invoke();if(SUCCEEDED(hr))return;}
                    }
                    if(FAILED(hr)&&hr!=stale_provider)check(hr,("Invoke control "+std::to_string(id)).c_str());
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            throw std::runtime_error("Control unavailable: "+std::to_string(id));
        };
        auto invoke_name=[&](const wchar_t* name) {
            constexpr std::wstring_view prefix=L"Выбрать DNS ";const std::wstring_view requested(name);
            if(requested.starts_with(prefix)&&child(hwnd,25720)){const auto provider=std::wstring(requested.substr(prefix.size()));for(int attempt=0;attempt<30;++attempt){auto list=child(hwnd,25720);Ptr<IUIAutomationElement> table;if(list&&SUCCEEDED(automation->ElementFromHandle(list,table.put()))&&table.p){VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(provider.c_str());Ptr<IUIAutomationCondition> condition;auto hr=automation->CreatePropertyCondition(UIA_NamePropertyId,v,condition.put());VariantClear(&v);if(SUCCEEDED(hr)&&condition.p){Ptr<IUIAutomationElement> row;hr=table->FindFirst(TreeScope_Descendants,condition.p,row.put());if(SUCCEEDED(hr)&&row.p){Ptr<IUIAutomationSelectionItemPattern> selection;hr=row->GetCurrentPatternAs(UIA_SelectionItemPatternId,__uuidof(IUIAutomationSelectionItemPattern),reinterpret_cast<void**>(selection.put()));if(SUCCEEDED(hr)&&selection.p&&SUCCEEDED(selection->Select()))return;}}}std::this_thread::sleep_for(std::chrono::milliseconds(100));}throw std::runtime_error("Actual native DNS provider selection unavailable");}

            for(int attempt=0;attempt<30;++attempt){
                Ptr<IUIAutomationElement> page;auto page_hr=automation->ElementFromHandle(hwnd,page.put());if(FAILED(page_hr)&&page_hr!=stale_provider)check(page_hr,"page element");if(!page.p){std::this_thread::sleep_for(std::chrono::milliseconds(100));continue;}
                VARIANT value;VariantInit(&value);value.vt=VT_BSTR;value.bstrVal=SysAllocString(name);Ptr<IUIAutomationCondition> condition;
                check(automation->CreatePropertyCondition(UIA_NamePropertyId,value,condition.put()),"Name condition");VariantClear(&value);
                Ptr<IUIAutomationElement> control;auto hr=page->FindFirst(TreeScope_Descendants,condition.p,control.put());
                if(SUCCEEDED(hr)&&control.p){Ptr<IUIAutomationInvokePattern> action;hr=control->GetCurrentPatternAs(UIA_InvokePatternId,__uuidof(IUIAutomationInvokePattern),reinterpret_cast<void**>(action.put()));
                    if(SUCCEEDED(hr)&&action.p){hr=action->Invoke();if(SUCCEEDED(hr))return;}
                }
                if(FAILED(hr)&&hr!=stale_provider)check(hr,"named action");
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            std::wcerr<<L"UIA missing named control: "<<name<<L"\n";throw std::runtime_error("Named button not exposed after bounded stale-provider recovery");
        };
        auto read_edit=[&](int id) {
            Ptr<IUIAutomationElement> control;check(automation->ElementFromHandle(child(hwnd,id),control.put()),"edit element");
            Ptr<IUIAutomationValuePattern> value;check(control->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())),"edit value");
            BSTR text=nullptr;check(value->get_CurrentValue(&text),"read edit value");std::wstring result=text?text:L"";SysFreeString(text);return result;
        };
        if(!media_only&&!radio_only&&!dish_only&&!qr_only&&!catalog_only&&!dbip_only){
            if(child(hwnd,25030)||child(hwnd,25031)||child(hwnd,25032)||child(hwnd,25033))throw std::runtime_error("Duplicate app-owned caption controls present");
            const auto style=GetWindowLongPtrW(hwnd,GWL_STYLE);if((style&WS_OVERLAPPEDWINDOW)!=WS_OVERLAPPEDWINDOW)throw std::runtime_error("Native standard frame missing");auto system_menu=GetSystemMenu(hwnd,FALSE);if(!system_menu||GetMenuState(system_menu,SC_CLOSE,MF_BYCOMMAND)==static_cast<UINT>(-1)||GetMenuState(system_menu,SC_MINIMIZE,MF_BYCOMMAND)==static_cast<UINT>(-1)||GetMenuState(system_menu,SC_MAXIMIZE,MF_BYCOMMAND)==static_cast<UINT>(-1))throw std::runtime_error("Native system menu commands missing");
            auto native_caption=[&]{TITLEBARINFO title{sizeof(title)};if(!GetTitleBarInfo(hwnd,&title)||(title.rgstate[0]&STATE_SYSTEM_INVISIBLE)||title.rcTitleBar.bottom<=title.rcTitleBar.top)throw std::runtime_error("Actual native title bar unavailable");POINT origin{};ClientToScreen(hwnd,&origin);if(title.rcTitleBar.bottom>origin.y)throw std::runtime_error("Native title overlaps client");POINT p{(title.rcTitleBar.left+title.rcTitleBar.right)/2,(title.rcTitleBar.top+title.rcTitleBar.bottom)/2};DWORD_PTR answer=0;if(!SendMessageTimeoutW(hwnd,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y),SMTO_ABORTIFHUNG,1000,&answer)||answer!=HTCAPTION)throw std::runtime_error("Native caption hit test unavailable");return p;};
            const auto p=native_caption();auto stable_nav=child(hwnd,100);auto stable_footer=child(hwnd,227);if(!stable_nav||!stable_footer)throw std::runtime_error("Persistent shell landmarks missing");
            PostMessageW(hwnd,WM_NCLBUTTONDBLCLK,HTCAPTION,MAKELPARAM(p.x,p.y));if(!until([&]{return IsZoomed(hwnd)&&child(hwnd,100)==stable_nav&&child(hwnd,227)==stable_footer;}))throw std::runtime_error("Native double-click maximize/persistent shell failed");
            const auto p2=native_caption();PostMessageW(hwnd,WM_NCLBUTTONDBLCLK,HTCAPTION,MAKELPARAM(p2.x,p2.y));if(!until([&]{return !IsZoomed(hwnd)&&child(hwnd,100)==stable_nav&&child(hwnd,227)==stable_footer;}))throw std::runtime_error("Native double-click restore/persistent shell failed");
            PostMessageW(hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0);if(!until([&]{return !IsWindowVisible(hwnd)||IsIconic(hwnd);}))throw std::runtime_error("Native caption minimize did not work");SendMessageW(hwnd,WM_COMMAND,9101,0);if(!until([&]{return IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&child(hwnd,100)==stable_nav&&child(hwnd,227)==stable_footer;}))throw std::runtime_error("Tray restore after caption minimize failed");
            SetWindowPos(hwnd,HWND_TOP,10,10,1069,650,SWP_SHOWWINDOW);std::ofstream(evidence/L"caption-entry-point.txt")<<"Actual Windows standard single frame/titlebar and native HTCAPTION, double-click maximize/restore, minimize/tray restore, stable sidebar/footer HWNDs. OS color is native; physical Snap or actual pointer drag not claimed.\n";
        }
        if(dbip_only){
            auto fixture_csv=evidence/L"owned-asn.csv";{std::ofstream f(fixture_csv,std::ios::binary);f<<"198.51.100.0,198.51.100.255,64496,Owned UI Provider\n";}
            auto has_text=[&](const wchar_t* expected){struct Context{const wchar_t* expected;bool found=false;};Context context{expected};EnumChildWindows(hwnd,[](HWND w,LPARAM p){auto& c=*reinterpret_cast<Context*>(p);wchar_t value[256]{};DWORD_PTR got=0;if(SendMessageTimeoutW(w,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,200,&got)&&std::wstring(value)==c.expected){c.found=true;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&context));return context.found;};
            invoke_id(101);invoke_name(L"IP и подсети");invoke_name(L"База адресов DB-IP · Частично");
            if(!until([&]{return child(hwnd,4941);}))throw std::runtime_error("DB-IP base screen missing");
            invoke_id(4941);HWND dialog=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetWindow(w,GW_OWNER)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;},30))throw std::runtime_error("DB-IP native file dialog missing");
            HWND filename=nullptr;if(!until([&]{struct C{HWND result;};C c{nullptr};EnumChildWindows(dialog,[](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(w)||!IsWindowEnabled(w))return TRUE;
                if(GetDlgCtrlID(w)==edt1){c->result=w;return FALSE;}for(auto parent=GetParent(w);parent;parent=GetParent(parent)){if(GetDlgCtrlID(parent)==cmb13){c->result=w;return FALSE;}if(GetClassLongPtrW(parent,GCW_ATOM)==32770)break;}return TRUE;},reinterpret_cast<LPARAM>(&c));filename=c.result;return filename!=nullptr;}))throw std::runtime_error("DB-IP file name field missing");
            DWORD_PTR msg=0;if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(fixture_csv.c_str()),SMTO_ABORTIFHUNG,3000,&msg)||!msg)throw std::runtime_error("DB-IP filename write failed");
            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,IDOK)));
            if(!until([&]{return has_text(L"Установлено диапазонов: 1 · Локальный файл")&&child(hwnd,4947)&&std::filesystem::is_regular_file(data/L"dbip-asn.sqlite");},30))throw std::runtime_error("DB-IP native import result missing");
            invoke_id(4947);if(!until([&]{return child(hwnd,4942);}))throw std::runtime_error("DB-IP lookup tab missing");
            auto edit=child(hwnd,10);if(!edit||!SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"198.51.100.50"),SMTO_ABORTIFHUNG,1000,&msg)||!msg)throw std::runtime_error("DB-IP query input");
            invoke_id(4942);if(!until([&]{return has_text(L"AS64496 · Owned UI Provider")&&has_text(L"198.51.100.0 — 198.51.100.255");},30))throw std::runtime_error("DB-IP actual lookup UI missing");
            snapshot(hwnd,evidence/L"dbip-offline-lookup.png");const DWORD clipboard_before=GetClipboardSequenceNumber();invoke_name(L"Копировать CIDR");
            if(!until([&]{if(GetClipboardSequenceNumber()==clipboard_before||GetClipboardOwner()!=hwnd||!OpenClipboard(nullptr))return false;auto mem=GetClipboardData(CF_UNICODETEXT);bool ok=false;if(mem){auto p=static_cast<const wchar_t*>(GlobalLock(mem));if(p){ok=std::wstring(p)==L"198.51.100.0/24";GlobalUnlock(mem);}}CloseClipboard();return ok;}))throw std::runtime_error("DB-IP CIDR clipboard not confirmed: sequence "+std::to_string(clipboard_before)+" -> "+std::to_string(GetClipboardSequenceNumber())+" app owner="+std::to_string(GetClipboardOwner()==hwnd));
            invoke_id(4949);if(!until([&]{return has_text(L"ASN или начало имени провайдера");}))throw std::runtime_error("DB-IP provider tab missing");
            edit=child(hwnd,10);if(!edit||!SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"AS64496"),SMTO_ABORTIFHUNG,1000,&msg)||!msg)throw std::runtime_error("DB-IP provider input");
            invoke_name(L"Найти диапазоны");if(!until([&]{return has_text(L"AS64496 · Owned UI Provider")&&has_text(L"Найдено на странице: 1 · смещение 0");},30))throw std::runtime_error("DB-IP actual provider query result missing");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("DB-IP UI window did not close");
            CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();
            std::cout<<"PASS real local DB-IP file picker, ASN installation, offline IP/provider search and CIDR clipboard"<<std::endl;return 0;
        }
        if(catalog_only){
            auto has_text=[&](const wchar_t* expected){struct Context{const wchar_t* expected;bool found=false;};Context context{expected};EnumChildWindows(hwnd,[](HWND w,LPARAM p){auto& c=*reinterpret_cast<Context*>(p);wchar_t value[256]{};DWORD_PTR got=0;if(SendMessageTimeoutW(w,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,200,&got)&&std::wstring(value)==c.expected){c.found=true;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&context));return context.found;};
            auto verify_route=[&](const wchar_t* group,const wchar_t* item,const wchar_t* actual){invoke_id(101);if(!until([&]{return has_text(group);}))throw std::runtime_error("Tool catalog group absent");
                invoke_name(group);if(!until([&]{return has_text(item);}))throw std::runtime_error("Localized implemented catalog item absent");
                invoke_name(item);if(!until([&]{return has_text(actual);}))throw std::runtime_error("Catalog item did not open its implemented screen");
                if(has_text(L"Недоступно в этой сборке"))throw std::runtime_error("Working tool still presents unavailable placeholder");};
            verify_route(L"Сайты и SEO",L"Полный обход сайта · Частично",L"Начать аудит");
            verify_route(L"Сайты и SEO",L"Метрики поиска · Частично",L"PageSpeed · смартфон");
            verify_route(L"Моя сеть",L"Подключения · Частично",L"Сервер · SSH / SFTP");
            verify_route(L"Моя сеть",L"Доступ извне · Частично",L"Проверить с текущей сети");
            auto set_exposure=[&](int id,const wchar_t* text){auto edit=child(hwnd,id);DWORD_PTR n=0;if(!edit||!SendMessageTimeoutW(edit,WM_SETTEXT,0,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&n)||!n)throw std::runtime_error("Exposure field write failed");};
            set_exposure(10,L"owned.example");set_exposure(11,L"443,80");invoke_id(4951);
            if(!until([&]{return has_text(L"owned.example · 80,443");}))throw std::runtime_error("Saved exposure endpoint missing");
            set_exposure(10,L"other.example");invoke_name(L"Выбрать");
            if(!until([&]{return has_text(L"owned.example");}))throw std::runtime_error("Saved target not restored");
            invoke_name(L"Убрать");if(!until([&]{return !has_text(L"owned.example · 80,443");}))throw std::runtime_error("Saved target not removed");

            verify_route(L"Моя сеть",L"Роутеры · Частично",L"Прочитать RouterOS");
            if(!has_text(L"Прочитать OpenWrt")||!has_text(L"Выбрать сертификат PEM")||!child(hwnd,4952)||!child(hwnd,4953)||(GetWindowLongPtrW(child(hwnd,4953),GWL_STYLE)&ES_PASSWORD)==0)throw std::runtime_error("Router form or protected password missing");
            {
                LoopbackFixture owned_router;auto endpoint=L"https://127.0.0.1:"+std::to_wstring(owned_router.port);set_exposure(10,endpoint.c_str());set_exposure(4952,L"owned-router-fixture");set_exposure(4953,L"owned-fixture-secret");
                std::size_t prior=0;{contour::Store fixture(data,true);prior=fixture.reports().size();}
                invoke_id(25611);HWND confirm=nullptr;
                if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{},title[128]{};GetClassNameW(w,cls,64);GetWindowTextW(w,title,128);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&std::wstring(title)==L"Подтверждение владельца"&&GetDlgItem(w,IDNO)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));confirm=c.result;return confirm!=nullptr;},12))throw std::runtime_error("Exact router approval after passive scope missing");
                std::wstring preview;struct Preview{std::wstring* text;};Preview value{&preview};EnumChildWindows(confirm,[](HWND w,LPARAM p){auto* v=reinterpret_cast<Preview*>(p);wchar_t cls[64]{},text[4096]{};DWORD_PTR got=0;GetClassNameW(w,cls,64);if(std::wstring(cls)==L"Static"&&SendMessageTimeoutW(w,WM_GETTEXT,4096,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got))*v->text+=text;return TRUE;},reinterpret_cast<LPARAM>(&value));
                if(preview.find(endpoint)==std::wstring::npos||preview.find(L"Локальный контроль")==std::wstring::npos||owned_router.accepted.load()!=0)throw std::runtime_error("Router approval not bound to exact owned local endpoint or connection started before consent");
                PostMessageW(confirm,WM_COMMAND,MAKEWPARAM(IDNO,BN_CLICKED),0);if(!until([&]{auto status=child(hwnd,25610);wchar_t text[512]{};DWORD_PTR got=0;return !IsWindow(confirm)&&status&&SendMessageTimeoutW(status,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text).find(L"Чтение отменено")!=std::wstring::npos;}))throw std::runtime_error("Router owner denial not applied");
                {contour::Store saved(data,true);const auto report_count=saved.reports().size();auto field=child(hwnd,4953);DWORD_PTR draft_length=0;const bool got_draft=field&&SendMessageTimeoutW(field,WM_GETTEXTLENGTH,0,0,SMTO_ABORTIFHUNG,1000,&draft_length)!=0;
                    auto login=child(hwnd,4952);wchar_t login_value[128]{};DWORD_PTR login_count=0;const bool got_login=login&&SendMessageTimeoutW(login,WM_GETTEXT,128,reinterpret_cast<LPARAM>(login_value),SMTO_ABORTIFHUNG,1000,&login_count)!=0&&std::wstring_view(login_value)==L"owned-router-fixture";
                    const auto accepted=owned_router.accepted.load(),requests=owned_router.requests.load();if(report_count!=prior||accepted!=0||requests!=0||!got_draft||draft_length!=std::wstring_view(L"owned-fixture-secret").size()||!got_login){std::cerr<<"Declined router report count "<<prior<<" -> "<<report_count<<", TCP "<<accepted<<", API "<<requests<<", password length message "<<got_draft<<"/"<<draft_length<<", exact login retained "<<got_login<<"\n";throw std::runtime_error("Declined router scope changed report, connection or typed draft");}}
                std::ofstream(evidence/L"router-owned-approval-declined.txt")<<"Actual passive localhost scope then explicit exact endpoint owner dialog declined; zero accepted TCP connections/API requests, no report or credential send.\n";
            }
            verify_route(L"Телевидение",L"Источники · Доступно",L"Импорт M3U из файла");
            verify_route(L"Телевидение",L"Проверка потоков · Доступно",L"Проверить поток");
            auto stream=child(hwnd,10);if(!stream||!(GetWindowLongPtrW(stream,GWL_STYLE)&ES_PASSWORD))throw std::runtime_error("Stream URL must be masked");
            verify_route(L"Телевидение",L"ТВ в локальной сети · Частично",L"Сохранить udpxy");
            verify_route(L"Телевидение",L"Поиск по маске · Частично",L"Подготовить варианты");
            if(auto mask=child(hwnd,10);!mask||!(GetWindowLongPtrW(mask,GWL_STYLE)&ES_PASSWORD))throw std::runtime_error("Mask URL must be masked");
            auto mask=child(hwnd,10);DWORD_PTR sent=0;
            if(!SendMessageTimeoutW(mask,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"http://127.0.0.1:12345/live/%02d{1-2}.ts"),SMTO_ABORTIFHUNG,1000,&sent)||!sent)throw std::runtime_error("Mask fixture text write failed");
            invoke_id(4930);
            if(!until([&]{return child(hwnd,4931)&&has_text(L"Подготовлено: 2 вариантов. Сервер: http://127.0.0.1:12345. Запросы не отправлены.");}))throw std::runtime_error("Mask offline preview not observed");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Catalog window did not close");
            CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();
            std::cout<<"PASS nine localized catalog routes open actual controls; no network actions"<<std::endl;return 0;
        }
        if(qr_only){
            // Exact small upstream ZXing 3.2.2 Aztec test image (same Apache-2.0 fixture as native decoder test).
            const unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,126,0,0,0,126,1,0,0,0,0,202,88,152,37,0,0,0,169,73,68,65,84,120,1,181,212,135,13,132,64,12,68,209,145,92,128,75,114,235,46,105,11,176,244,15,95,228,10,152,33,63,210,38,16,255,25,15,140,118,142,83,218,181,92,144,173,228,130,209,206,38,128,142,35,45,119,208,54,32,104,73,163,2,76,48,201,168,182,9,179,57,101,2,232,209,47,46,56,37,21,192,190,179,76,48,217,163,215,136,43,104,19,112,36,85,192,5,225,3,154,83,177,179,0,27,240,121,173,70,50,193,36,250,52,97,128,15,56,159,225,144,109,130,61,58,122,5,48,193,100,7,173,236,73,124,0,61,170,215,47,129,35,19,140,118,150,10,218,7,64,240,254,183,141,202,4,175,58,5,159,134,244,0,255,241,192,3,135,91,139,143,137,207,111,164,0,0,0,0,73,69,78,68,174,66,96,130};
            auto image=evidence/L"owned-aztec.png";{std::ofstream f(image,std::ios::binary);f.write(reinterpret_cast<const char*>(png),sizeof(png));}
            std::cout<<"QR: open Overview scanner"<<std::endl;invoke_id(4920);
            if(!until([&]{return child(hwnd,4921);}))throw std::runtime_error("QR native view missing");
            invoke_id(4921);HWND dialog=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetWindow(w,GW_OWNER)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;},30))throw std::runtime_error("QR native file dialog missing");
            HWND filename=nullptr;if(!until([&]{struct C{HWND result;};C c{nullptr};EnumChildWindows(dialog,[](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(w)||!IsWindowEnabled(w))return TRUE;
                if(GetDlgCtrlID(w)==edt1){c->result=w;return FALSE;}for(auto parent=GetParent(w);parent;parent=GetParent(parent)){if(GetDlgCtrlID(parent)==cmb13){c->result=w;return FALSE;}if(GetClassLongPtrW(parent,GCW_ATOM)==32770)break;}return TRUE;},reinterpret_cast<LPARAM>(&c));filename=c.result;return filename!=nullptr;}))throw std::runtime_error("QR file name field missing");
            DWORD_PTR msg=0;if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(image.c_str()),SMTO_ABORTIFHUNG,3000,&msg)||!msg)throw std::runtime_error("QR filename write failed");
            std::wstring actual(32768,0);if(!SendMessageTimeoutW(filename,WM_GETTEXT,actual.size(),reinterpret_cast<LPARAM>(actual.data()),SMTO_ABORTIFHUNG,3000,&msg))throw std::runtime_error("QR filename read failed");actual.resize(msg);if(actual!=image.wstring())throw std::runtime_error("QR file name mismatch");
            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,IDOK)));
            auto note=[&]{auto c=child(hwnd,4922);wchar_t text[256]{};DWORD_PTR got=0;if(!c||!SendMessageTimeoutW(c,WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got))return std::wstring{};return std::wstring(text);};
            if(!until([&]{return note().find(L"Найдено: 1")!=std::wstring::npos&&child(hwnd,4923);},30))throw std::runtime_error("QR asynchronous recognition not observed");
            snapshot(hwnd,evidence/L"qr-image-recognition.png");invoke_id(4923);
            if(!until([&]{return note()==L"Результат очищен"&&!child(hwnd,4923);}))throw std::runtime_error("QR clear not reflected");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("QR window did not close");
            CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();return 0;
        }
        if(dish_only){
            auto open_dish=[&]{std::cout<<"DVB: open Tools"<<std::endl;invoke_id(101);std::cout<<"DVB: open Television"<<std::endl;invoke_name(L"Телевидение");std::cout<<"DVB: open Satellite"<<std::endl;invoke_name(L"Спутниковая антенна · Доступно");};
            auto text_is=[&](int id,const wchar_t* expected){auto c=child(hwnd,id);if(!c)return false;wchar_t text[256]{};DWORD_PTR got=0;return SendMessageTimeoutW(c,WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text)==expected;};
            auto count_is=[&](int n){auto c=child(hwnd,4649);if(!c)return false;wchar_t text[256]{};DWORD_PTR got=0;return SendMessageTimeoutW(c,WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text).find(L"Записей: "+std::to_wstring(n)+L" ·")!=std::wstring::npos;};
            auto catalog=evidence/L"owned-dvb.csv";
            {std::ofstream f(catalog,std::ios::binary);f<<"Fixture satellite;36;Fixture channel;Owned;12345 H;FTA;TV\nOther satellite;19.2;Second channel;Owned;11111 V;CA;TV\n";}
            SetWindowPos(hwnd,nullptr,10,10,1200,900,SWP_NOZORDER|SWP_SHOWWINDOW);
            open_dish();
            if(!until([&]{return child(hwnd,4640)&&child(hwnd,4645)&&child(hwnd,4646);}))throw std::runtime_error("DVB satellite form missing");
            std::cout<<"DVB: form shown, file chooser"<<std::endl;invoke_id(4645);HWND dialog=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetWindow(w,GW_OWNER)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;},30))throw std::runtime_error("DVB native file dialog missing");
            HWND filename=nullptr;if(!until([&]{struct C{HWND result;};C c{nullptr};EnumChildWindows(dialog,[](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(w)||!IsWindowEnabled(w))return TRUE;
                if(GetDlgCtrlID(w)==edt1){c->result=w;return FALSE;}for(auto parent=GetParent(w);parent;parent=GetParent(parent)){if(GetDlgCtrlID(parent)==cmb13){c->result=w;return FALSE;}if(GetClassLongPtrW(parent,GCW_ATOM)==32770)break;}return TRUE;},reinterpret_cast<LPARAM>(&c));filename=c.result;return filename!=nullptr;}))throw std::runtime_error("DVB filename missing");
            DWORD_PTR msg=0;if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(catalog.c_str()),SMTO_ABORTIFHUNG,3000,&msg)||!msg)throw std::runtime_error("DVB filename write failed");
            std::wstring actual(32768,0);if(!SendMessageTimeoutW(filename,WM_GETTEXT,actual.size(),reinterpret_cast<LPARAM>(actual.data()),SMTO_ABORTIFHUNG,3000,&msg))throw std::runtime_error("DVB filename read failed");actual.resize(msg);if(actual!=catalog.wstring())throw std::runtime_error("DVB filename mismatch");
            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,IDOK)));
            if(!until([&]{auto status=child(hwnd,4647);if(!status)return false;wchar_t value[512]{};DWORD_PTR got=0;return SendMessageTimeoutW(status,WM_GETTEXT,512,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(value).find(L"Импорт: 2 записей")!=std::wstring::npos;},20))throw std::runtime_error("DVB imported row count absent");

            std::cout<<"DVB: imported both selected catalogue rows"<<std::endl;
            invoke_id(4660);if(!until([&]{return text_is(4660,L"★");}))throw std::runtime_error("DVB favourite did not become starred");invoke_id(4653);if(!until([&]{return count_is(1);}))throw std::runtime_error("DVB starred row filter not applied");
            std::cout<<"DVB: selected favourite filter, choose channel"<<std::endl;invoke_name(L"Fixture channel");
            if(!until([&]{return text_is(12,L"36.000000");}))throw std::runtime_error("DVB chosen orbital position did not populate native edit");
            auto set_edit=[&](int id,const wchar_t* text){for(int attempt=0;attempt<30;++attempt){auto current=child(hwnd,id);if(current){Ptr<IUIAutomationElement> control;auto hr=automation->ElementFromHandle(current,control.put());if(SUCCEEDED(hr)&&control.p){Ptr<IUIAutomationValuePattern> value;hr=control->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put()));if(SUCCEEDED(hr)&&value.p){auto b=SysAllocString(text);if(!b)throw std::runtime_error("DVB value allocation failed");hr=value->SetValue(b);SysFreeString(b);if(SUCCEEDED(hr))return;}}if(FAILED(hr)&&hr!=stale_provider)check(hr,"DVB coordinate value");}std::this_thread::sleep_for(std::chrono::milliseconds(100));}throw std::runtime_error("DVB coordinate edit unavailable");};
            std::cout<<"DVB: enter observer coordinates"<<std::endl;set_edit(10,L"47.25");set_edit(11,L"39.72");invoke_id(4640);
            if(!until([&]{auto status=child(hwnd,4641);if(!status||!child(hwnd,4642))return false;wchar_t text[512]{};DWORD_PTR got=0;return SendMessageTimeoutW(status,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text).find(L"Азимут")!=std::wstring::npos&&std::wstring(text).find(L"угол места")!=std::wstring::npos;}))throw std::runtime_error("DVB computed result missing");
            snapshot(hwnd,evidence/L"dish-geometry.png");
            invoke_id(4654);if(!until([&]{return text_is(4654,L"Над горизонтом ✓")&&count_is(1);}))throw std::runtime_error("DVB above-horizon filter removed in-range fixture");
            invoke_id(4643);if(!until([&]{return child(hwnd,4644)!=nullptr;},30))throw std::runtime_error("DVB real sensor snapshot missing");
            snapshot(hwnd,evidence/L"dish-sensors.png");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("DVB app did not close");
            DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);if(exit!=0)throw std::runtime_error("DVB app exit not clean");CloseHandle(process.hProcess);process.hProcess=nullptr;
            std::filesystem::remove(catalog);
            if(!CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Restart DVB app");
            CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;
            if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("Restarted DVB app window missing");
            open_dish();
            if(!until([&]{auto status=child(hwnd,4647);if(!status)return false;wchar_t text[512]{};DWORD_PTR got=0;return SendMessageTimeoutW(status,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text).find(L"Локальный кэш: 2 записей")!=std::wstring::npos;}))throw std::runtime_error("DVB catalogue not restored from actual local storage");
            std::cout<<"DVB: catalogue restored; check persisted favourite"<<std::endl;invoke_id(4653);if(!until([&]{return count_is(1);}))throw std::runtime_error("DVB favourite not restored after restart");invoke_name(L"Fixture channel");if(!until([&]{return text_is(12,L"36.000000");}))throw std::runtime_error("DVB restored favourite is not the selected row");invoke_id(4653);if(!until([&]{return count_is(2);}))throw std::runtime_error("DVB all catalogue rows not restored");
            invoke_name(L"Second channel");if(!until([&]{return text_is(12,L"19.200000");}))throw std::runtime_error("DVB restored channel not selectable");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Restarted DVB app did not close");
            CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();return 0;
        }
        if(radio_only){
            auto csv=evidence/L"owned-radio.csv";
            {std::ofstream f(csv,std::ios::binary);f<<"time,sim,rat,serving,mcc,mnc,area,cid,pci,channel,dbm,detail,measured,latitude,longitude,accuracy\n"
                <<"1700000000000,SIM fixture,LTE,1,250,02,10,123,1,100,-75,,,47.2500,39.7200,10\n"
                <<"1700000001000,SIM fixture,LTE,1,250,02,10,123,1,100,-95,,,47.2501,39.7201,10\n";}
            SetWindowPos(hwnd,nullptr,10,10,1200,900,SWP_NOZORDER|SWP_SHOWWINDOW);
            invoke_id(186);invoke_name(L"Радиомонитор");
            if(!until([&]{return child(hwnd,4591);}))throw std::runtime_error("Radio monitor form missing");
            snapshot(hwnd,evidence/L"radio-monitor.png");
            invoke_id(186);invoke_name(L"Карта покрытия");if(!until([&]{return child(hwnd,4592)&&child(hwnd,4593)&&child(hwnd,4596);}))throw std::runtime_error("Coverage map form missing");
            invoke_id(4592);HWND dialog=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetWindow(w,GW_OWNER)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;},30))throw std::runtime_error("Coverage native file dialog missing");
            // The Explorer-style file dialog recreates its filename edit while initializing.
            // Resolve the actual live control on each attempt; require exact WM_GETTEXT readback.
            HWND filename=nullptr;DWORD last_write_error=0,last_read_error=0;unsigned filename_attempts=0;DWORD_PTR msg=0;
            if(!until([&]{++filename_attempts;struct C{HWND result;};C c{nullptr};EnumChildWindows(dialog,[](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(w)||!IsWindowEnabled(w))return TRUE;
                if(GetDlgCtrlID(w)==edt1){c->result=w;return FALSE;}for(auto parent=GetParent(w);parent;parent=GetParent(parent)){if(GetDlgCtrlID(parent)==cmb13){c->result=w;return FALSE;}if(GetClassLongPtrW(parent,GCW_ATOM)==32770)break;}return TRUE;},reinterpret_cast<LPARAM>(&c));filename=c.result;if(!filename||!IsWindow(filename))return false;
                msg=0;SetLastError(0);if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(csv.c_str()),SMTO_ABORTIFHUNG,1000,&msg)||!msg){last_write_error=GetLastError();return false;}
                std::wstring actual(32768,0);msg=0;SetLastError(0);if(!SendMessageTimeoutW(filename,WM_GETTEXT,actual.size(),reinterpret_cast<LPARAM>(actual.data()),SMTO_ABORTIFHUNG,1000,&msg)){last_read_error=GetLastError();return false;}actual.resize(msg);return actual==csv.wstring();
            },15))throw std::runtime_error("Coverage filename exact write/readback failed after "+std::to_string(filename_attempts)+" live edit resolutions; Win32 write="+std::to_string(last_write_error)+" read="+std::to_string(last_read_error));
            std::cout<<"PASS actual coverage dialog filename write/readback, attempts="<<filename_attempts<<"\n";
            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,IDOK)));
            if(!until([&]{auto status=child(hwnd,4594);if(!status)return false;wchar_t value[512]{};DWORD_PTR got=0;return SendMessageTimeoutW(status,WM_GETTEXT,512,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(value).find(L"Измерений импортировано: 2")!=std::wstring::npos;},20))throw std::runtime_error("Coverage imported row count absent");
            // The import label is created before the final layout. Wait for the real map
            // child to be visible, then scroll its full drawing region into the viewport.
            MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi))throw std::runtime_error("Coverage display bounds unavailable");
            RECT work=mi.rcWork;SetWindowPos(hwnd,HWND_TOP,work.left,work.top,std::min<int>(1100,work.right-work.left),std::min<int>(720,work.bottom-work.top),SWP_SHOWWINDOW);
            HWND surface=nullptr;
            if(!until([&]{surface=child(hwnd,4596);return surface&&IsWindowVisible(surface)&&GetParent(surface)!=nullptr;}))throw std::runtime_error("Coverage map not shown");
            bool positioned=false;RECT bounds{};
            for(int i=0;i<30;++i){surface=child(hwnd,4596);if(!surface)break;RECT area{};GetWindowRect(GetParent(surface),&area);GetWindowRect(surface,&bounds);
                if(bounds.top>=area.top&&bounds.bottom<=area.bottom&&bounds.left>=work.left&&bounds.right<=work.right&&bounds.top>=work.top&&bounds.bottom<=work.bottom){positioned=true;break;}
                SendMessageW(hwnd,WM_VSCROLL,bounds.top<area.top?SB_LINEUP:SB_LINEDOWN,0);std::this_thread::sleep_for(std::chrono::milliseconds(80));}
            if(!positioned)throw std::runtime_error("Coverage native map could not be scrolled into the visible display");
            SetForegroundWindow(hwnd);RedrawWindow(surface,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
            RECT rect{};GetClientRect(surface,&rect);int w=rect.right,h=rect.bottom;if(w<100||h<100)throw std::runtime_error("Coverage drawing surface too small");
            auto verify_pixels=[&](bool printed){
                auto screen=GetDC(printed?surface:nullptr);if(!screen)return false;auto dc=CreateCompatibleDC(screen);auto bitmap=CreateCompatibleBitmap(screen,w,h);auto old=SelectObject(dc,bitmap);
                bool drawn=printed?PrintWindow(surface,dc,PW_CLIENTONLY)!=FALSE:BitBlt(dc,0,0,w,h,screen,bounds.left,bounds.top,SRCCOPY|CAPTUREBLT)!=FALSE;
                SelectObject(dc,old);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
                std::vector<std::uint32_t> pixels(static_cast<std::size_t>(w)*h);auto count=drawn?GetDIBits(dc,bitmap,0,static_cast<UINT>(h),pixels.data(),&info,DIB_RGB_COLORS):0;
                DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(printed?surface:nullptr,screen);if(count!=h)return false;
                unsigned green=0,amber=0;for(auto p:pixels){if((p&0xffffff)==0x69d09d)++green;if((p&0xffffff)==0xe6b35d)++amber;}return green>=4&&amber>=4;
            };
            // PrintWindow on child HWND is not guaranteed by DWM on hosted Server.
            // If unavailable, read actual on-screen native pixels, with the exact same color assertions.
            if(!verify_pixels(true)&&!until([&]{return verify_pixels(false);},5))throw std::runtime_error("Measured green/amber signal colors missing in native map print and visible desktop pixels");
            snapshot(hwnd,evidence/L"radio-coverage.png");
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Radio app did not close");
            DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);if(exit!=0)throw std::runtime_error("Radio app exit not clean");CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();return 0;
        }
        if(media_only) {
            auto text=[](HWND control){
                if(!control)return std::wstring{};
                DWORD_PTR n=0,result=0;
                if(!SendMessageTimeoutW(control,WM_GETTEXTLENGTH,0,0,SMTO_ABORTIFHUNG,1000,&n)||n>65536)return std::wstring{};
                std::wstring value(static_cast<std::size_t>(n)+1,0);
                if(!SendMessageTimeoutW(control,WM_GETTEXT,value.size(),reinterpret_cast<LPARAM>(value.data()),SMTO_ABORTIFHUNG,1000,&result))return std::wstring{};
                value.resize(static_cast<std::size_t>(result));return value;
            };
            auto wav=evidence/L"owned-silence.wav";media_wav_fixture(wav);
            invoke_id(103);
            if(!until([&]{return child(hwnd,209)!=nullptr;}))throw std::runtime_error("Media entry absent from Data");
            invoke_id(209);
            if(!until([&]{return child(hwnd,210)!=nullptr;}))throw std::runtime_error("Local player page missing");
            invoke_id(210);HWND dialog=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t name[64]{};GetClassNameW(w,name,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(name)==L"#32770"){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;},30)){
                std::cerr<<"Native file dialog not observed: process alive="<<(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT)
                    <<" owner enabled="<<IsWindowEnabled(hwnd)<<" owner visible="<<IsWindowVisible(hwnd)<<" current media button="<<(child(hwnd,210)!=nullptr)<<"\n";
                EnumWindows([](HWND w,LPARAM p){DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(pid==static_cast<DWORD>(p)){wchar_t cls[128]{};GetClassNameW(w,cls,128);std::wcerr<<L"UI process window: "<<cls<<L" visible="<<IsWindowVisible(w)<<L" enabled="<<IsWindowEnabled(w)<<L"\n";}return TRUE;},static_cast<LPARAM>(process.dwProcessId));
                try{snapshot(hwnd,evidence/L"08-media-dialog-timeout.png");}catch(...){}
                throw std::runtime_error("Native file dialog missing");
            }
            // Operate the ordinary Windows open dialog; no test-only app command line.
            // CDM_SETCONTROLTEXT is a WM_USER message: cross-process pointer arguments
            // are not marshalled. Locate the actual filename edit and use WM_SETTEXT.
            HWND filename=nullptr;
            if(!until([&]{struct C{HWND result;};C c{nullptr};EnumChildWindows(dialog,[](HWND w,LPARAM p){
                auto* c=reinterpret_cast<C*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);
                if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(w)||!IsWindowEnabled(w))return TRUE;
                if(GetDlgCtrlID(w)==edt1){c->result=w;return FALSE;}
                for(auto parent=GetParent(w);parent;parent=GetParent(parent)){
                    if(GetDlgCtrlID(parent)==cmb13){c->result=w;return FALSE;}
                    if(GetClassLongPtrW(parent,GCW_ATOM)==32770)break;
                }
                return TRUE;},reinterpret_cast<LPARAM>(&c));filename=c.result;return filename!=nullptr;}))throw std::runtime_error("Filename edit absent");
            DWORD_PTR result_text=0;
            if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(wav.c_str()),SMTO_ABORTIFHUNG,3000,&result_text)||!result_text)throw std::runtime_error("Filename edit write failed");
            std::wstring actual(32768,0);
            if(!SendMessageTimeoutW(filename,WM_GETTEXT,actual.size(),reinterpret_cast<LPARAM>(actual.data()),SMTO_ABORTIFHUNG,3000,&result_text))throw std::runtime_error("Filename edit read failed");
            actual.resize(static_cast<std::size_t>(result_text));if(actual!=wav.wstring())throw std::runtime_error("Filename was not set");
            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,IDOK)));
            if(!until([&]{return !IsWindow(dialog)||!IsWindowVisible(dialog);}))throw std::runtime_error("Open-file dialog did not accept selection");
            if(!until([&]{auto status=text(child(hwnd,220));return status.find(L"Готов к запуску")!=std::wstring::npos||status.find(L"недоступна")!=std::wstring::npos||status.find(L"Ошибка")!=std::wstring::npos;},20))throw std::runtime_error("Media opening timed out");
            auto status=text(child(hwnd,220));snapshot(hwnd,evidence/L"08-media-ready.png");int result=0;
            if(status.find(L"недоступна")!=std::wstring::npos){std::ofstream receipt(evidence/L"media-entry-point.txt");receipt<<"SKIP: optional Media Foundation unavailable; normal Contour entry and local-file UI observed. Playback NOT verified.\n";result=77;}
            else {
                if(status.find(L"Готов к запуску")==std::wstring::npos)throw std::runtime_error("Media engine failed before ready");
                invoke_id(211);if(!until([&]{return text(child(hwnd,220)).find(L"Воспроизведение")!=std::wstring::npos&&text(child(hwnd,221)).starts_with(L"00:00:01");}))throw std::runtime_error("GUI native playback clock did not advance");
                invoke_id(212);if(!until([&]{return text(child(hwnd,220)).find(L"Пауза")!=std::wstring::npos;}))throw std::runtime_error("GUI pause was not observed");
                invoke_id(101);std::this_thread::sleep_for(std::chrono::milliseconds(150));invoke_id(103);
                if(!until([&]{return child(hwnd,220)!=nullptr;}))throw std::runtime_error("Media page lost after root switch");
                if(text(child(hwnd,220)).find(L"Пауза")==std::wstring::npos)throw std::runtime_error("Media native state lost after root switch");
                SetWindowPos(hwnd,nullptr,0,0,1200,780,SWP_NOMOVE|SWP_NOZORDER);std::this_thread::sleep_for(std::chrono::milliseconds(150));
                if(text(child(hwnd,220)).find(L"Пауза")==std::wstring::npos)throw std::runtime_error("Media native state lost after resize");
                invoke_id(214);if(!until([&]{return child(hwnd,400)!=nullptr;}))throw std::runtime_error("Media report missing");auto report=read_edit(400);
                if(report.find(L"native_first_frame=no")==std::wstring::npos||report.find(wav.wstring())!=std::wstring::npos)throw std::runtime_error("Media report invents a frame or leaks source path");
                snapshot(hwnd,evidence/L"09-media-observation.png");
                std::ofstream receipt(evidence/L"media-entry-point.txt");receipt<<"PASS: ordinary Contour.exe -> Data -> local player -> native file dialog -> owned silent WAV -> real CANPLAY/PLAYING/clock/PAUSE; root and resize preserve state; in-app observation omits source path and never claims audio first frame. Seek/reopen are covered separately by windows-native-media. No MP4/video acceptance claimed.\n";
            }
            PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Media app did not close");DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);if(exit!=0)throw std::runtime_error("Media app exit was not clean");CloseHandle(process.hProcess);process.hProcess=nullptr;CoUninitialize();return result;
        }
        invoke_id(100);invoke_name(L"Телевидение");
        if(!until([&]{return child(hwnd,291)&&child(hwnd,292)&&child(hwnd,293)&&child(hwnd,295);}))throw std::runtime_error("IPTV and XMLTV native controls missing");
        snapshot(hwnd,evidence/L"17-iptv.png");
        invoke_id(100);invoke_name(L"Проверить сайт");invoke_name(L"SEO и обход");
        if(!until([&]{return child(hwnd,10)&&child(hwnd,11)&&child(hwnd,12)&&child(hwnd,14);}))throw std::runtime_error("Native SEO crawl form missing");
        snapshot(hwnd,evidence/L"18-seo.png");
        invoke_id(100);
        if(!until([&]{return child(hwnd,226)&&!child(hwnd,14);}))throw std::runtime_error("Overview did not settle after SEO");
        invoke_name(L"Проверить сайт");invoke_name(L"Метрики Google и Яндекс");
        if(!until([&]{return child(hwnd,296)&&child(hwnd,297);}))throw std::runtime_error("Metrics protected-key controls missing");
        snapshot(hwnd,evidence/L"19-metrics.png");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,296);}))throw std::runtime_error("Overview did not settle after metrics");
        invoke_name(L"Проверить сайт");invoke_name(L"Наблюдение за сайтами");invoke_name(L"Добавить сайт");
        if(!until([&]{return child(hwnd,10)&&child(hwnd,11)&&child(hwnd,12)&&child(hwnd,14);}))throw std::runtime_error("Monitor editor controls missing");
        snapshot(hwnd,evidence/L"20-site-watch.png");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,14);}))throw std::runtime_error("Overview did not settle after monitor");
        std::size_t external_before=0;{contour::Store saved(data,true);for(const auto& r:saved.reports())if(r.title=="Внешний IP")++external_before;}
        invoke_id(186);if(!until([&]{return child(hwnd,25600)!=nullptr;}))throw std::runtime_error("Passive My Network entry missing");invoke_id(25600);
        std::wstring observed_network,observed_ip;
        if(!until([&]{auto c=child(hwnd,25601),ip=child(hwnd,25602);wchar_t text[512]{},address[2048]{};DWORD_PTR got=0;
            if(!c||!ip||!SendMessageTimeoutW(c,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||!SendMessageTimeoutW(ip,WM_GETTEXT,2048,reinterpret_cast<LPARAM>(address),SMTO_ABORTIFHUNG,500,&got))return false;
            observed_network=text;observed_ip=address;return observed_network.starts_with(L"Сеть наблюдается")||observed_network==L"Наблюдение текущей сети подтверждено";},12)||!observed_ip.starts_with(L"IP: ")||observed_ip.size()<5)throw std::runtime_error("Actual passive network readout unavailable");
        {contour::Store saved(data,true);std::size_t count=0;for(const auto& r:saved.reports())if(r.title=="Внешний IP")++count;if(count!=external_before)throw std::runtime_error("Opening passive network view triggered external IP measurement");}
        snapshot(hwnd,evidence/L"network-passive-scope.png");std::ofstream(evidence/L"network-passive-scope.txt")<<"Actual local adapter/IP/DNS/gateway and effective route readout; NLM status "<<contour::utf8(observed_network)<<"; no external IP report created.\n";
        invoke_id(186);if(!until([&]{return child(hwnd,25040)!=nullptr;}))throw std::runtime_error("Actual network adapter selector missing");
        std::set<std::int64_t> prior_lan;{contour::Store saved(data,true);for(const auto& r:saved.reports())if(r.title=="Соседи LAN")prior_lan.insert(r.id);const auto raw=saved.get("runtime-intent-v1");if(!raw.empty()&&contour::Json::parse(raw).value("routing",false))throw std::runtime_error("Passive LAN freshness fixture requires existing routing OFF");}
        invoke_name(L"Список известных соседей");
        std::int64_t actual_lan=0;if(!until([&]{try{contour::Store saved(data,true);for(const auto& r:saved.reports())if(r.title=="Соседи LAN"&&r.state==contour::TaskState::completed&&!prior_lan.contains(r.id)){actual_lan=r.id;return true;}}catch(...){}return false;},20))throw std::runtime_error("Actual passive ARP/ND report missing");
        invoke_id(186);if(!until([&]{return child(hwnd,25603)&&child(hwnd,25604);}))throw std::runtime_error("Actual passive LAN report entry missing");
        SendMessageW(hwnd,WM_POWERBROADCAST,PBT_APMSUSPEND,0);SendMessageW(hwnd,WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC,0);
        std::wstring stale_button,stale_count;
        if(!until([&]{auto b=child(hwnd,25603),c=child(hwnd,25604);wchar_t text[512]{},count[128]{};DWORD_PTR got=0;if(!b||!c||!SendMessageTimeoutW(b,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||!SendMessageTimeoutW(c,WM_GETTEXT,128,reinterpret_cast<LPARAM>(count),SMTO_ABORTIFHUNG,500,&got))return false;stale_button=text;stale_count=count;return stale_button==L"Открыть предыдущий снимок LAN"&&stale_count==L"Не проверено";},14))throw std::runtime_error("Prior real LAN report presented as current after observed route epoch change: "+contour::utf8(stale_button)+" / "+contour::utf8(stale_count));
        snapshot(hwnd,evidence/L"network-lan-previous.png");std::ofstream(evidence/L"network-lan-previous.txt")<<"Actual owned CI passive ARP/ND report #"<<actual_lan<<"; simulated OS suspend/resume notification while routing OFF invalidated current receipt, previous-only UI. No network mutation/packet probe.\n";
        invoke_id(186);invoke_name(L"Скорость сети");invoke_name(L"Автоподбор · 16 серверов");
        snapshot(hwnd,evidence/L"21-speed-servers.png");
        invoke_id(100);if(!until([&]{return child(hwnd,226);}))throw std::runtime_error("Overview did not settle after speed servers");
        auto transport_port=[&](int id){auto w=child(hwnd,id);if(!w)return std::wstring{};wchar_t b[64]{};DWORD_PTR n=0;if(!SendMessageTimeoutW(w,WM_GETTEXT,64,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&n))return std::wstring{};return std::wstring(b);};
        invoke_id(186);invoke_name(L"MQTT · сообщения устройств");
        if(!until([&]{return child(hwnd,4530)&&child(hwnd,4531)&&child(hwnd,4532)&&child(hwnd,4533)&&child(hwnd,4534);}))throw std::runtime_error("MQTT native form missing");
        if(transport_port(4531)!=L"8883"||!(GetWindowLongPtrW(child(hwnd,4534),GWL_STYLE)&ES_PASSWORD))throw std::runtime_error("MQTT TLS default or private password field missing");
        snapshot(hwnd,evidence/L"22-mqtt-form.png");
        invoke_name(L"MQTT / 1883");if(!until([&]{return child(hwnd,4531)&&transport_port(4531)==L"1883";}))throw std::runtime_error("MQTT plain selection not applied");
        invoke_name(L"Назад");invoke_name(L"Telnet / TCP · консоль");
        if(!until([&]{return child(hwnd,4540)&&child(hwnd,4541);}))throw std::runtime_error("Console native form missing");
        if(transport_port(4541)!=L"992")throw std::runtime_error("Console TLS default not applied");
        snapshot(hwnd,evidence/L"23-console-form.png");
        invoke_name(L"Raw TCP");if(!until([&]{return child(hwnd,4541)&&transport_port(4541)==L"443";}))throw std::runtime_error("Raw TLS selection missing");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4541);}))throw std::runtime_error("Overview did not settle after console");
        invoke_id(186);invoke_name(L"UPnP / DLNA · медиасервер");
        if(!until([&]{return child(hwnd,4550)!=nullptr;}))throw std::runtime_error("DLNA native description input missing");
        snapshot(hwnd,evidence/L"24-dlna-form.png");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4550);}))throw std::runtime_error("Overview did not settle after DLNA");
        invoke_id(186);invoke_name(L"ONVIF · камеры");if(!until([&]{return child(hwnd,4560)&&child(hwnd,4561)&&child(hwnd,4562);}))throw std::runtime_error("ONVIF form missing");if(!(GetWindowLongPtrW(child(hwnd,4562),GWL_STYLE)&ES_PASSWORD))throw std::runtime_error("ONVIF password not masked");snapshot(hwnd,evidence/L"25-onvif-form.png");invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4560);}))throw std::runtime_error("Overview did not settle after ONVIF");
        invoke_id(186);invoke_name(L"RDP · удалённый рабочий стол");if(!until([&]{return child(hwnd,4570)&&child(hwnd,4571)&&child(hwnd,4572);}))throw std::runtime_error("RDP form missing");
        if(transport_port(4571)!=L"3389")throw std::runtime_error("RDP port default");snapshot(hwnd,evidence/L"26-rdp-form.png");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4570);}))throw std::runtime_error("Overview did not settle after RDP");
        invoke_id(186);invoke_name(L"Общие папки · SMB3");if(!until([&]{return child(hwnd,4580)&&child(hwnd,4581)&&child(hwnd,4582)&&child(hwnd,4583)&&child(hwnd,4584);}))throw std::runtime_error("SMB3 form missing");if(!(GetWindowLongPtrW(child(hwnd,4584),GWL_STYLE)&ES_PASSWORD))throw std::runtime_error("SMB3 password not masked");snapshot(hwnd,evidence/L"27-smb3-form.png");invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4580);}))throw std::runtime_error("Overview did not settle after SMB3");
        invoke_id(186);invoke_name(L"Поиск сервисов · mDNS / WS-Discovery");if(!until([&]{return child(hwnd,4587);}))throw std::runtime_error("LAN service discovery form missing");snapshot(hwnd,evidence/L"28-lan-services.png");invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,4587);}))throw std::runtime_error("Overview did not settle after LAN discovery");
        invoke_id(183);
        if(!until([&]{return child(hwnd,5322)&&child(hwnd,5323)&&child(hwnd,5324)&&child(hwnd,5416)&&child(hwnd,5417);}))throw std::runtime_error("Reference DNS workspace tabs absent");invoke_id(5322);
        if(!until([&]{return child(hwnd,5320)&&child(hwnd,5321)&&child(hwnd,5322)&&child(hwnd,5323)&&child(hwnd,5324);}))throw std::runtime_error("Smart DNS three-section comparison UI absent");
        snapshot(hwnd,evidence/L"29-smart-dns-comparison.png");
        invoke_id(5323);
        if(!until([&]{return child(hwnd,5113)&&child(hwnd,5114)&&!child(hwnd,5320);}))throw std::runtime_error("Smart DNS distinct catalog or exact HTTPS control unavailable");
        invoke_id(5114);
        // Invoke posts a click; wait for the visible selected state and reconstructed controls before the next click.
        if(!until([&]{auto ctl=child(hwnd,5114);if(!ctl)return false;wchar_t text[128]{};DWORD_PTR count=0;return SendMessageTimeoutW(ctl,WM_GETTEXT,128,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&count)&&std::wstring(text)==L"✓ Выбран DoH";}))throw std::runtime_error("Provider selection did not settle");
        invoke_id(5322);if(!until([&]{return child(hwnd,5321)&&!child(hwnd,5114);}))throw std::runtime_error("Selected provider did not return to comparison");
        invoke_id(5324);if(!until([&]{auto ctl=child(hwnd,5325);return ctl&&IsWindowEnabled(ctl);}))throw std::runtime_error("Selected native DoH provider unavailable on connection tab");
        invoke_id(5325);
        if(!until([&]{return child(hwnd,5115)&&child(hwnd,5116)&&child(hwnd,5117);},20))throw std::runtime_error("Smart DNS native listener not confirmed by ordinary UI");
        snapshot(hwnd,evidence/L"29-smart-dns-local-gateway.png");
        invoke_id(5115);
        if(!until([&]{return child(hwnd,5325)&&!child(hwnd,5116);},20))throw std::runtime_error("Smart DNS native listener stop not confirmed by ordinary UI");
        invoke_id(100);if(!until([&]{return child(hwnd,226)&&!child(hwnd,5113);}))throw std::runtime_error("Overview did not settle after Smart DNS");
        if(std::filesystem::is_regular_file(std::filesystem::path(argv[1]).parent_path()/L"Modules"/L"dpi"/L"ciadpi.exe")){
            invoke_id(184);
            HWND strategy_list=nullptr;if(!until([&]{strategy_list=child(hwnd,25730);DWORD_PTR count=0;return child(hwnd,274)&&strategy_list&&child(hwnd,25731)&&child(hwnd,25735)&&SendMessageTimeoutW(strategy_list,LVM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,1000,&count)&&count==32;}))throw std::runtime_error("DPI native 32-strategy table absent");
            wchar_t strategy_class[64]{};GetClassNameW(strategy_list,strategy_class,64);DWORD strategy_pid=0;GetWindowThreadProcessId(strategy_list,&strategy_pid);if(strategy_pid!=process.dwProcessId||std::wstring(strategy_class)!=WC_LISTVIEWW)throw std::runtime_error("DPI strategy list not native");
            {struct Buffer{HANDLE process;void* p;~Buffer(){if(p)VirtualFreeEx(process,p,0,MEM_RELEASE);}} memory{process.hProcess,VirtualAllocEx(process.hProcess,nullptr,sizeof(LVITEMW)+128*sizeof(wchar_t),MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)};if(!memory.p)throw std::runtime_error("Owned DPI native row receipt buffer unavailable");auto* remote_text=reinterpret_cast<wchar_t*>(static_cast<unsigned char*>(memory.p)+sizeof(LVITEMW));for(int n=0;n<32;++n){LVITEMW item{};item.iSubItem=4;item.pszText=remote_text;item.cchTextMax=128;SIZE_T bytes=0;DWORD_PTR result=0;wchar_t text[128]{};if(!WriteProcessMemory(process.hProcess,memory.p,&item,sizeof(item),&bytes)||bytes!=sizeof(item)||!SendMessageTimeoutW(strategy_list,LVM_GETITEMTEXTW,n,reinterpret_cast<LPARAM>(memory.p),SMTO_ABORTIFHUNG,1000,&result)||!result||!ReadProcessMemory(process.hProcess,remote_text,text,sizeof(text),&bytes)||bytes!=sizeof(text)||std::wstring(text)!=L"Не измерено")throw std::runtime_error("Unmeasured native DPI strategy has invented result");}}
            auto dpi_saved=[&]{contour::Store owned(data,true);return std::pair{owned.get("dpi-options-v2"),owned.get("runtime-intent-v1")};};const auto before_strategy=dpi_saved();
            auto native_dpi_select=[&](const wchar_t* name){Ptr<IUIAutomationElement> table;check(automation->ElementFromHandle(strategy_list,table.put()),"DPI native list accessibility");VARIANT value;VariantInit(&value);value.vt=VT_BSTR;value.bstrVal=SysAllocString(name);Ptr<IUIAutomationCondition> condition;check(automation->CreatePropertyCondition(UIA_NamePropertyId,value,condition.put()),"DPI native row name");VariantClear(&value);Ptr<IUIAutomationElement> row;check(table->FindFirst(TreeScope_Descendants,condition.p,row.put()),"DPI native row");if(!row.p)throw std::runtime_error("DPI native named row unavailable");Ptr<IUIAutomationSelectionItemPattern> selection;check(row->GetCurrentPatternAs(UIA_SelectionItemPatternId,__uuidof(IUIAutomationSelectionItemPattern),reinterpret_cast<void**>(selection.put())),"DPI row selection");check(selection->Select(),"Select DPI native row");if(!until([&]{wchar_t text[256]{};DWORD_PTR got=0;auto ctl=child(hwnd,25735);return ctl&&SendMessageTimeoutW(ctl,WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(text).starts_with(std::wstring(L"В таблице: ")+name);}))throw std::runtime_error("DPI native selected-row detail unavailable");};
            native_dpi_select(L"Split 2");if(dpi_saved()!=before_strategy)throw std::runtime_error("DPI table selection silently changed persisted profile/runtime");invoke_id(25731);
            auto saved_preset=[&](contour::DpiStrategy strategy){try{const auto state=dpi_saved();const auto data=contour::Json::parse(state.first);wchar_t text[256]{};DWORD_PTR got=0;auto detail=child(hwnd,25735);const auto expected=strategy==contour::DpiStrategy::split2?L"Сохранён: Split 2":L"Сохранён: Split 1";return !data.value("custom",true)&&data.value("preset",-1)==static_cast<int>(strategy)&&state.second==before_strategy.second&&child(hwnd,25730)==strategy_list&&detail&&SendMessageTimeoutW(detail,WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(text).find(expected)!=std::wstring::npos;}catch(...){return false;}};
            if(!until([&]{return saved_preset(contour::DpiStrategy::split2);}))throw std::runtime_error("DPI native explicit select not persisted");native_dpi_select(L"Split 1");invoke_id(25731);if(!until([&]{return saved_preset(contour::DpiStrategy::split1);}))throw std::runtime_error("DPI native preset restore not persisted");
            snapshot(hwnd,evidence/L"dpi-native-strategies-32-owned.png");
            invoke_name(L"Запустить локальный шлюз");
            auto dpi_status=[&]{auto control=child(hwnd,274);if(!control)return std::wstring{};wchar_t buffer[512]{};DWORD_PTR count=0;if(!SendMessageTimeoutW(control,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count))return std::wstring{};return std::wstring(buffer);};
            if(!until([&]{return dpi_status().find(L"Слушатель подтверждён")!=std::wstring::npos;},20))throw std::runtime_error("Native DPI UI did not observe verified listener");
            if(!until([&]{auto button=child(hwnd,5112);return button&&IsWindowEnabled(button);}))throw std::runtime_error("Direct active DPI check button unavailable");
            snapshot(hwnd,evidence/L"16-dpi-listener.png");
            {
                auto child=memory_owned_child(process.dwProcessId,std::filesystem::path(argv[1]).parent_path()/L"Modules"/L"dpi"/L"ciadpi.exe");
                contour::Json rows=contour::Json::array();
                for(int n=0;n<5;++n){
                    rows.push_back({{"contour",memory_sample(process.hProcess)},{"byedpi",memory_sample(child.handle)}});
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                save_memory_receipt(evidence/L"resource-memory-ui.json",{{"phase","contour-and-byedpi-listening-no-forwarded-workload"},{"sample_interval_ms",500},{"samples",rows}});
            }

            {contour::Store intent(data,true);if(!contour::Json::parse(intent.get("runtime-intent-v1")).at("dpi").get<bool>())throw std::runtime_error("Manual DPI ON not persisted");}
            const auto prior_dpi=dpi_status();invoke_id(5342);if(!until([&]{return child(hwnd,25071)!=nullptr;}))throw std::runtime_error("DPI constructor entry absent");invoke_id(25071);if(!until([&]{return child(hwnd,25073)&&child(hwnd,10)&&child(hwnd,11)&&child(hwnd,12);}))throw std::runtime_error("DPI constructor fields absent");
            auto set_dpi=[&](int id,const wchar_t* value){DWORD_PTR got=0;auto field=child(hwnd,id);if(!field||!SendMessageTimeoutW(field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got)||!got)throw std::runtime_error("Constructor field input failed");};
            set_dpi(10,L"2+s");set_dpi(11,L"1+s");set_dpi(12,L"3+s");invoke_id(25073);
            if(!until([&]{try{contour::Store saved(data,true);auto options=contour::Json::parse(saved.get("dpi-options-v2"));return options.value("custom",false)&&options.value("split",std::string{})=="2+s"&&options.value("tls_record",std::string{})=="1+s"&&options.value("disorder",std::string{})=="3+s";}catch(...){return false;}}))throw std::runtime_error("DPI constructor selection not persisted while active");
            if(!until([&]{wchar_t text[512]{};DWORD_PTR got=0;auto ctl=child(hwnd,25136);return ctl&&SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(text).find(L"Профиль сохранён на следующий запуск")!=std::wstring::npos&&child(hwnd,25073)&&child(hwnd,25075);}))throw std::runtime_error("DPI selected-vs-running feedback not rendered");snapshot(hwnd,evidence/L"dpi-constructor-saved-active.png");
            invoke_id(5340);if(!until([&]{return dpi_status()==prior_dpi;}))throw std::runtime_error("Saving DPI constructor restarted or changed running listener");
            invoke_name(L"Остановить");
            if(!until([&]{return dpi_status()==L"Выключен";}))throw std::runtime_error("Native DPI UI did not observe stop");
            {contour::Store intent(data,true);if(contour::Json::parse(intent.get("runtime-intent-v1")).at("dpi").get<bool>())throw std::runtime_error("Manual DPI OFF not persisted");}
            std::size_t old_cards=0;std::string old_runtime;{contour::Store saved(data,true);old_cards=contour::routing_cards(saved).size();old_runtime=saved.get("runtime-intent-v1");}
            auto text_of=[&](int id){auto ctl=child(hwnd,id);wchar_t text[4096]{};DWORD_PTR got=0;if(!ctl||!SendMessageTimeoutW(ctl,WM_GETTEXT,4096,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got))return std::wstring{};return std::wstring(text);};
            // The Start page also owns 25137 ("Настроить карточку"), and UIA
            // Invoke returns before the asynchronous Apps tab transition completes.
            // Require the actual Apps action and a fresh native HWND, not the old
            // enabled Start action sharing that ID.
            const auto start_draft=child(hwnd,25137);invoke_id(5343);
            if(!until([&]{auto fresh=child(hwnd,25137);return fresh&&fresh!=start_draft&&IsWindowEnabled(fresh)&&text_of(25137)==L"Создать карточку для YouTube"&&text_of(5370)==L"Локальный шлюз · ByeDPI";})){std::cerr<<"DPI Apps draft readiness: section "<<contour::utf8(text_of(5370))<<" action "<<contour::utf8(text_of(25137))<<" fresh="<<(child(hwnd,25137)!=start_draft)<<"\n";try{snapshot(hwnd,evidence/L"dpi-routing-draft-readiness-failed.png");}catch(...){}throw std::runtime_error("Actual DPI Apps draft action absent");}
            snapshot(hwnd,evidence/L"dpi-apps-create-draft-ready.png");invoke_id(25137);
            if(!until([&]{return text_of(5370)==L"Маршрутизация"&&text_of(10)==L"YouTube · DPI"&&text_of(12).find(L"googlevideo.com")!=std::wstring::npos&&child(hwnd,5120);})) {std::cerr<<"DPI route draft actual section="<<contour::utf8(text_of(5370))<<" name="<<contour::utf8(text_of(10))<<" domains_googlevideo="<<(text_of(12).find(L"googlevideo.com")!=std::wstring::npos)<<" browser_picker="<<bool(child(hwnd,5120))<<" apps_action="<<contour::utf8(text_of(25137))<<"\n";try{snapshot(hwnd,evidence/L"dpi-routing-draft-populate-failed.png");}catch(...){}throw std::runtime_error("Actual DPI routing draft not populated in Routing section");}
            {contour::Store saved(data,true);if(contour::routing_cards(saved).size()!=old_cards||saved.get("runtime-intent-v1")!=old_runtime)throw std::runtime_error("Opening DPI draft modified saved card or runtime");}
            snapshot(hwnd,evidence/L"dpi-routing-draft.png");
        }
        if(std::filesystem::is_regular_file(std::filesystem::path(argv[1]).parent_path()/L"Modules"/L"xray"/L"xray.exe")){
            invoke_id(182);
            if(!until([&]{return child(hwnd,4677)!=nullptr;}))throw std::runtime_error("Routing monitor entry unavailable");invoke_id(4677);
            if(!until([&]{return child(hwnd,4670)&&child(hwnd,4672)&&child(hwnd,4675)&&child(hwnd,4676);}))throw std::runtime_error("Routing monitor controls absent");
            {wchar_t text[256]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(child(hwnd,4672),WM_GETTEXT,256,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||std::wstring(text)!=L"Нет измеренных данных"||IsWindowEnabled(child(hwnd,4676)))throw std::runtime_error("Inactive routing monitor fabricated measurements or enabled report");}
            snapshot(hwnd,evidence/L"15-routing-monitor.png");invoke_id(25500);
            if(!until([&]{auto control=child(hwnd,25501);if(!control)return false;wchar_t value[256]{};DWORD_PTR got=0;return SendMessageTimeoutW(control,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(value)==L"Туннель выключен · нет измерений выходов";}))throw std::runtime_error("Inactive route traffic fabricated data");
            snapshot(hwnd,evidence/L"15-card-traffic-inactive.png");invoke_id(182);if(!until([&]{return child(hwnd,4677)&&!child(hwnd,25501);}))throw std::runtime_error("Traffic monitor did not return to routing");invoke_id(4677);if(!until([&]{return child(hwnd,5101)&&child(hwnd,25500)&&child(hwnd,25550);}))throw std::runtime_error("Routing monitor return unavailable");
            std::set<std::string> selected_apps;std::size_t domain_only=0;{contour::Store saved(data,true);for(const auto& card:contour::routing_cards(saved))if(card.enabled){if(card.executables.empty())++domain_only;else for(const auto& path:card.executables)selected_apps.insert(contour::app_socket_path_key(path));}}
            invoke_id(25550);const auto expected_socket_scope=L"Точных EXE: "+std::to_wstring(selected_apps.size())+L" · только домены: "+std::to_wstring(domain_only)+L" (без привязки к процессу)";
            if(!until([&]{auto description=child(hwnd,25551),scope=child(hwnd,25552);auto title=child(hwnd,5370);wchar_t title_text[128]{};DWORD_PTR title_got=0;if(!description||!scope||!title||!SendMessageTimeoutW(title,WM_GETTEXT,128,reinterpret_cast<LPARAM>(title_text),SMTO_ABORTIFHUNG,500,&title_got)||std::wstring(title_text)!=L"Маршрутизация")return false;wchar_t text[1024]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(scope,WM_GETTEXT,1024,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||std::wstring(text)!=expected_socket_scope)return false;std::fill(text,text+1024,wchar_t{});if(!SendMessageTimeoutW(description,WM_GETTEXT,1024,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||std::wstring(text).find(L"Это не трафик туннеля")==std::wstring::npos)return false;return selected_apps.empty()?child(hwnd,25553)!=nullptr:child(hwnd,25560)!=nullptr;}))throw std::runtime_error("Actual passive selected EXE scope missing or domain-only incorrectly attributed");
            snapshot(hwnd,evidence/L"15-selected-app-sockets.png");invoke_id(182);if(!until([&]{return child(hwnd,4677)&&!child(hwnd,25552);}))throw std::runtime_error("Socket monitor did not return to routing");invoke_id(4677);if(!until([&]{return child(hwnd,5101)&&child(hwnd,25550);}))throw std::runtime_error("Monitor return after passive app sockets unavailable");invoke_id(5101);
            if(!until([&]{auto control=child(hwnd,5100);if(!control)return false;wchar_t value[256]{};DWORD_PTR got=0;return SendMessageTimeoutW(control,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(value)==L"Нет свежих данных карточек";}))throw std::runtime_error("Inactive card monitor fabricated observations");
            snapshot(hwnd,evidence/L"15-card-pool-monitor-inactive.png");invoke_id(182);if(!until([&]{return child(hwnd,4677)&&!child(hwnd,4675);}))throw std::runtime_error("Routing monitor did not return to cards");
            invoke_name(L"Добавить карточку");
            if(!until([&]{return child(hwnd,5120)!=nullptr;}))throw std::runtime_error("Installed browser picker entry missing");
            invoke_id(5120);
            if(!until([&]{return child(hwnd,5121)!=nullptr;}))throw std::runtime_error("Installed browser inventory page missing");
            snapshot(hwnd,evidence/L"15-installed-browsers.png");
            if(child(hwnd,5122)){
                invoke_id(5122);
                if(!until([&]{return child(hwnd,5120)&&!child(hwnd,5121);}))throw std::runtime_error("Browser selection did not return to card");
                auto exe_field=child(hwnd,11);wchar_t exe[4096]{};DWORD_PTR count=0;
                if(!exe_field||!SendMessageTimeoutW(exe_field,WM_GETTEXT,4096,reinterpret_cast<LPARAM>(exe),SMTO_ABORTIFHUNG,1000,&count)||std::wstring(exe).find(L".exe")==std::wstring::npos)throw std::runtime_error("Browser selection did not append canonical exe");
                // Preserve the original domain-only card regression below.
                DWORD_PTR cleared=0;if(!SendMessageTimeoutW(exe_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""),SMTO_ABORTIFHUNG,1000,&cleared))throw std::runtime_error("Could not clear fixture card executable");
            }else{
                invoke_name(L"Назад");
                if(!until([&]{return child(hwnd,5120)!=nullptr;}))throw std::runtime_error("Could not return from empty installed browser inventory");
            }
            invoke_name(L"ChatGPT");
            invoke_name(L"Сохранить карточку");
            if(!until([&]{auto control=child(hwnd,272);if(!control)return false;wchar_t buffer[512]{};DWORD_PTR count=0;if(!SendMessageTimeoutW(control,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count))return false;return std::wstring(buffer)==L"Карточка сохранена";}))throw std::runtime_error("Routing card was not saved in GUI");
            snapshot(hwnd,evidence/L"15-routing-card.png");
            invoke_name(L"Выключить");
            if(!until([&]{auto c=child(hwnd,272);wchar_t b[256]{};DWORD_PTR got=0;return c&&SendMessageTimeoutW(c,WM_GETTEXT,256,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(b)==L"Карточка выключена";}))throw std::runtime_error("Inline card switch off not applied");
            invoke_name(L"Включить");
            if(!until([&]{auto c=child(hwnd,272);wchar_t b[256]{};DWORD_PTR got=0;return c&&SendMessageTimeoutW(c,WM_GETTEXT,256,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(b)==L"Карточка включена";}))throw std::runtime_error("Inline card switch on not applied");
            // A saved enabled domain-only ChatGPT card must never invent a per-process/socket association.
            std::size_t domain_cards=0;std::set<std::string> exact_exes;{contour::Store saved(data,true);for(const auto& c:contour::routing_cards(saved))if(c.enabled){if(c.executables.empty())++domain_cards;else for(const auto& path:c.executables)exact_exes.insert(contour::app_socket_path_key(path));}}
            if(!domain_cards)throw std::runtime_error("Expected actual enabled domain-only fixture card");
            invoke_id(4677);if(!until([&]{return child(hwnd,25550)!=nullptr;}))throw std::runtime_error("Passive socket monitor entry absent after card save");invoke_id(25550);
            const auto domain_scope=L"Точных EXE: "+std::to_wstring(exact_exes.size())+L" · только домены: "+std::to_wstring(domain_cards)+L" (без привязки к процессу)";
            if(!until([&]{auto c=child(hwnd,25552);wchar_t b[512]{};DWORD_PTR got=0;return c&&SendMessageTimeoutW(c,WM_GETTEXT,512,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(b)==domain_scope&&(exact_exes.empty()?child(hwnd,25553)&&!child(hwnd,25560):child(hwnd,25560)!=nullptr);}))throw std::runtime_error("Domain-only card incorrectly attributed to an EXE");
            snapshot(hwnd,evidence/L"15-domain-only-app-sockets.png");invoke_id(182);if(!until([&]{return child(hwnd,4677)&&!child(hwnd,25552);}))throw std::runtime_error("Passive monitor close not applied");
            {
                // Actual positive UI evidence: a disposable exact path of this test process only.
                // Both ends of the extra TCP connection and the UDP endpoint stay on owned loopback.
                if(!exact_exes.empty())throw std::runtime_error("Owned positive socket fixture requires the isolated domain-only baseline");
                wchar_t own_image[32768]{};const auto own_length=GetModuleFileNameW(nullptr,own_image,32768);if(!own_length||own_length>=32768)throw std::runtime_error("Owned UI test image path unavailable");
                const auto owned_exe=contour::canonical_executable(std::filesystem::path(own_image));
                auto sample_owned=[&]()->std::optional<contour::AppSocketRow>{auto sample=contour::read_app_socket_counts({owned_exe});if(sample.rows.size()!=1||!sample.rows[0].instances||!sample.rows[0].tcp_established||!sample.rows[0].udp_bound)return {};return sample.rows[0];};
                auto initial=sample_owned();if(!initial)throw std::runtime_error("Actual owned UI socket baseline unavailable");
                std::this_thread::sleep_for(std::chrono::milliseconds(150));auto baseline=sample_owned();if(!baseline||baseline->instances!=initial->instances||baseline->tcp_established!=initial->tcp_established||baseline->udp_bound!=initial->udp_bound)throw std::runtime_error("Owned UI socket baseline was not stable");
                struct OwnedSockets{std::array<SOCKET,4> s{INVALID_SOCKET,INVALID_SOCKET,INVALID_SOCKET,INVALID_SOCKET};bool wsa=false;OwnedSockets(){WSADATA data{};wsa=WSAStartup(MAKEWORD(2,2),&data)==0;if(!wsa)throw std::runtime_error("Owned UI Winsock");}~OwnedSockets(){for(auto x:s)if(x!=INVALID_SOCKET)closesocket(x);if(wsa)WSACleanup();}} sockets;
                sockaddr_in endpoint{};endpoint.sin_family=AF_INET;endpoint.sin_addr.s_addr=htonl(INADDR_LOOPBACK);int endpoint_size=sizeof(endpoint);
                sockets.s[0]=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);sockets.s[1]=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);sockets.s[3]=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
                if(sockets.s[0]==INVALID_SOCKET||sockets.s[1]==INVALID_SOCKET||sockets.s[3]==INVALID_SOCKET||bind(sockets.s[0],reinterpret_cast<sockaddr*>(&endpoint),sizeof(endpoint))||listen(sockets.s[0],1)||getsockname(sockets.s[0],reinterpret_cast<sockaddr*>(&endpoint),&endpoint_size)||connect(sockets.s[1],reinterpret_cast<sockaddr*>(&endpoint),sizeof(endpoint)))throw std::runtime_error("Owned UI TCP pair setup");
                sockets.s[2]=accept(sockets.s[0],nullptr,nullptr);endpoint.sin_port=0;if(sockets.s[2]==INVALID_SOCKET||bind(sockets.s[3],reinterpret_cast<sockaddr*>(&endpoint),sizeof(endpoint)))throw std::runtime_error("Owned UI accepted TCP/UDP setup");
                std::optional<contour::AppSocketRow> measured;
                if(!until([&]{measured=sample_owned();return measured&&measured->instances==baseline->instances&&*measured->tcp_established==*baseline->tcp_established+2&&*measured->udp_bound==*baseline->udp_bound+1;},8))throw std::runtime_error("Actual owned UI socket delta not observed");
                const auto expected_counts=L"Процессы "+std::to_wstring(*measured->instances)+L"  ·  TCP Established "+std::to_wstring(*measured->tcp_established)+L"  ·  UDP bound "+std::to_wstring(*measured->udp_bound);
                struct TemporarySocketCard{std::filesystem::path directory;std::string id;~TemporarySocketCard(){if(!id.empty())try{contour::Store saved(directory);contour::delete_routing_card(saved,id);}catch(...){}}} temporary{data,contour::new_card_id()};
                std::set<std::string> original_ids;std::string original_runtime;
                {contour::Store saved(data);original_runtime=saved.get("runtime-intent-v1");for(const auto& c:contour::routing_cards(saved))original_ids.insert(c.id);
                    contour::RoutingCard card;card.id=temporary.id;card.name="Owned socket UI fixture";card.executables={owned_exe};card.mode=contour::CardMode::direct;card.enabled=true;contour::save_routing_card(saved,card);}
                invoke_id(182);if(!until([&]{return child(hwnd,4677)!=nullptr;}))throw std::runtime_error("Owned socket card did not return to routing");invoke_id(4677);if(!until([&]{return child(hwnd,25550)!=nullptr;}))throw std::runtime_error("Owned positive socket monitor entry unavailable");invoke_id(25550);
                const auto positive_scope=L"Точных EXE: 1 · только домены: "+std::to_wstring(domain_cards)+L" (без привязки к процессу)";
                std::wstring observed_values,observed_scope;
                if(!until([&]{auto c=child(hwnd,25560),scope=child(hwnd,25552);wchar_t values[512]{},scope_text[512]{};DWORD_PTR got=0;
                    const bool present=c&&scope&&SendMessageTimeoutW(c,WM_GETTEXT,512,reinterpret_cast<LPARAM>(values),SMTO_ABORTIFHUNG,500,&got)&&SendMessageTimeoutW(scope,WM_GETTEXT,512,reinterpret_cast<LPARAM>(scope_text),SMTO_ABORTIFHUNG,500,&got);
                    observed_values=values;observed_scope=scope_text;return present&&observed_values==expected_counts&&observed_scope==positive_scope;},12)){
                    snapshot(hwnd,evidence/L"15-owned-positive-app-sockets-failure.png");
                    throw std::runtime_error("Actual selected owned EXE socket values not visible: expected "+contour::utf8(expected_counts)+" / "+contour::utf8(positive_scope)+" observed "+contour::utf8(observed_values)+" / "+contour::utf8(observed_scope));
                }
                snapshot(hwnd,evidence/L"15-owned-positive-app-sockets.png");std::ofstream(evidence/L"15-owned-positive-app-sockets.txt")<<"Owned UI process only: actual native baseline TCP "<<*baseline->tcp_established<<" UDP "<<*baseline->udp_bound<<"; after loopback pair TCP "<<*measured->tcp_established<<" UDP "<<*measured->udp_bound<<"; exact same displayed counts, no tunnel activation.\n";
                invoke_id(182);if(!until([&]{return child(hwnd,4677)&&!child(hwnd,25552);}))throw std::runtime_error("Owned socket monitor did not close");
                {contour::Store saved(data);contour::delete_routing_card(saved,temporary.id);std::set<std::string> restored;for(const auto& c:contour::routing_cards(saved))restored.insert(c.id);if(restored!=original_ids||saved.get("runtime-intent-v1")!=original_runtime)throw std::runtime_error("Owned socket UI fixture cleanup changed other cards/runtime");temporary.id.clear();}
                invoke_id(182);if(!until([&]{return child(hwnd,4677)!=nullptr;}))throw std::runtime_error("Routing return after owned socket cleanup unavailable");
            }
            invoke_id(5303);
            if(!until([&]{return child(hwnd,5310)&&!child(hwnd,268)&&child(hwnd,5306)&&child(hwnd,5307)&&child(hwnd,5302)&&child(hwnd,5303)&&child(hwnd,5304)&&child(hwnd,4677)&&!child(hwnd,5301);}))throw std::runtime_error("Distinct server library not established with four scanner tabs and real secondary actions");
            snapshot(hwnd,evidence/L"15-uce-server-library.png");
            invoke_id(5306);if(!until([&]{return child(hwnd,5303)&&child(hwnd,5330)&&child(hwnd,5331)&&!child(hwnd,5310);}))throw std::runtime_error("UCE settings tab inaccessible");
            invoke_id(5307);
            if(!until([&]{return child(hwnd,268)!=nullptr;}))throw std::runtime_error("Gateway UI absent");
            invoke_name(L"Запустить прокси");
            HWND question=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND found;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,IDYES)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));question=c.found;return question!=nullptr;}))throw std::runtime_error("Direct route consent missing");
            PostMessageW(question,WM_COMMAND,MAKEWPARAM(IDYES,BN_CLICKED),0);
            auto status=[&]{auto control=child(hwnd,268);if(!control)return std::wstring{};wchar_t buffer[512]{};DWORD_PTR count=0;if(!SendMessageTimeoutW(control,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count))return std::wstring{};return std::wstring(buffer);};
            if(!until([&]{return status().find(L"слушатель подтверждён")!=std::wstring::npos;},20))throw std::runtime_error("Native gateway UI did not observe listener");
            if(!until([&]{return child(hwnd,4678)&&child(hwnd,4679)&&child(hwnd,4680);}))throw std::runtime_error("Current proxy health UI missing");
            {wchar_t text[512]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(child(hwnd,4680),WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||std::wstring(text).find(L"Пока не проверено")==std::wstring::npos)throw std::runtime_error("Untested active proxy incorrectly presented as reachable");}
            snapshot(hwnd,evidence/L"10-gateway-listener.png");
            invoke_id(5303);if(!until([&]{return child(hwnd,5310)&&!child(hwnd,268);}))throw std::runtime_error("Server library hidden with active proxy");
            invoke_id(5307);if(!until([&]{return status().find(L"слушатель подтверждён")!=std::wstring::npos;}))throw std::runtime_error("Tab navigation stopped active proxy");
            invoke_name(L"Остановить");
            if(!until([&]{return status()==L"Выключен";}))throw std::runtime_error("Gateway UI did not observe stop");
            auto profile_field=child(hwnd,10);if(!profile_field)throw std::runtime_error("Profile field missing");
            DWORD_PTR entered=0;const wchar_t* fixture_profile=L"socks5://fixture:synthetic-secret@127.0.0.1:3128";
            if(!SendMessageTimeoutW(profile_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(fixture_profile),SMTO_ABORTIFHUNG,1000,&entered)||!entered)throw std::runtime_error("Unable to enter owned fixture profile");
            if(!until([&]{return child(hwnd,5291)!=nullptr;}))throw std::runtime_error("Native SOCKS5 control absent");
            invoke_id(5291);
            if(!until([&]{auto value=status();return value.find(L"Нативный SOCKS5 TCP")!=std::wstring::npos&&value.find(L"слушатель подтверждён")!=std::wstring::npos;},20))throw std::runtime_error("Native SOCKS5 UI listener not confirmed");
            {wchar_t text[512]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(child(hwnd,4680),WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)||std::wstring(text).find(L"Пока не проверено")==std::wstring::npos)throw std::runtime_error("Native relay claimed upstream health without traffic");}
            invoke_name(L"Остановить");
            if(!until([&]{return status()==L"Выключен";}))throw std::runtime_error("Native SOCKS5 UI stop not confirmed");
            profile_field=child(hwnd,10);entered=0;
            if(!profile_field||!SendMessageTimeoutW(profile_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(fixture_profile),SMTO_ABORTIFHUNG,1000,&entered)||!entered)throw std::runtime_error("Unable to reenter owned fixture profile");
            invoke_name(L"Сохранить профиль");
            auto profile_status=[&]{auto control=child(hwnd,269);if(!control)return std::wstring{};wchar_t buffer[256]{};DWORD_PTR count=0;if(!SendMessageTimeoutW(control,WM_GETTEXT,256,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count))return std::wstring{};return std::wstring(buffer);};
            if(!until([&]{return profile_status()==L"Профиль сохранён";})){snapshot(hwnd,evidence/L"11-profile-save-failed.png");auto seen=profile_status();std::wcerr<<L"Observed save status: "<<seen<<L"\n";throw std::runtime_error("Profile save result not confirmed in native UI");}
            if(!until([&]{Ptr<IUIAutomationElement> page;check(automation->ElementFromHandle(hwnd,page.put()),"profile page");VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(L"socks5 · 127.0.0.1:3128");Ptr<IUIAutomationCondition> cond;check(automation->CreatePropertyCondition(UIA_NamePropertyId,v,cond.put()),"profile label");VariantClear(&v);Ptr<IUIAutomationElement> item;check(page->FindFirst(TreeScope_Descendants,cond.p,item.put()),"saved profile");return item.p!=nullptr;})){snapshot(hwnd,evidence/L"12-profile-list-failed.png");throw std::runtime_error("Saved fixture profile not visible");}
            snapshot(hwnd,evidence/L"11-profile-saved.png");
            invoke_name(L"Импорт подписок");
            if(!until([&]{return child(hwnd,270)!=nullptr&&child(hwnd,12)!=nullptr;}))throw std::runtime_error("Subscription view missing");
            auto body=child(hwnd,12);DWORD_PTR set_list=0;
            const wchar_t* synthetic_list=L"socks5://127.0.0.1:3129\r\nhttp://127.0.0.1:3130\r\nsocks5://127.0.0.1:3129#duplicate\r\nnot-a-profile";
            if(!SendMessageTimeoutW(body,WM_SETTEXT,0,reinterpret_cast<LPARAM>(synthetic_list),SMTO_ABORTIFHUNG,1000,&set_list)||!set_list)throw std::runtime_error("Subscription text input failed");
            invoke_name(L"Импортировать список");
            auto sub_status=[&]{auto control=child(hwnd,270);if(!control)return std::wstring{};wchar_t buffer[512]{};DWORD_PTR count=0;if(!SendMessageTimeoutW(control,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count))return std::wstring{};return std::wstring(buffer);};
            if(!until([&]{return sub_status().find(L"Добавлено: 2 · Дубли: 1 · Отклонено: 1")!=std::wstring::npos;})){snapshot(hwnd,evidence/L"13-subscription-failed.png");throw std::runtime_error("Subscription UI actual result not verified");}
            snapshot(hwnd,evidence/L"13-subscription-result.png");
            invoke_id(182);invoke_name(L"Локальный прокси");if(!until([&]{return child(hwnd,4681)!=nullptr;}))throw std::runtime_error("Stable pool entry absent");invoke_id(4681);if(!until([&]{return child(hwnd,4682)&&child(hwnd,4700)&&child(hwnd,4703);}))throw std::runtime_error("Pool profile selection controls absent");
            auto pool_label=[&](int id,const wchar_t* expected){auto c=child(hwnd,id);if(!c)return false;wchar_t text[128]{};DWORD_PTR got=0;return SendMessageTimeoutW(c,WM_GETTEXT,128,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(text)==expected;};
            if(IsWindowEnabled(child(hwnd,4682)))throw std::runtime_error("Pool enabled without explicit choices");invoke_id(4700);if(!until([&]{return pool_label(4700,L"✓ Основной");}))throw std::runtime_error("Pool primary not selected");invoke_id(4703);if(!until([&]{return pool_label(4703,L"✓ Резерв")&&IsWindowEnabled(child(hwnd,4682));}))throw std::runtime_error("Pool reserve not selected");if(!pool_label(4986,L"Режим: Основной → резервы"))throw std::runtime_error("Default pool policy missing");invoke_id(4981);if(!until([&]{return pool_label(4986,L"Режим: Ротация по таймеру · 1 мин");}))throw std::runtime_error("Timed pool policy missing");invoke_id(4987);if(!until([&]{return pool_label(4986,L"Режим: Лучший по рейтингу");}))throw std::runtime_error("Score policy missing");snapshot(hwnd,evidence/L"13-pool-selection.png");
            invoke_id(182);invoke_name(L"Добавить карточку");invoke_name(L"YouTube");invoke_name(L"Через сервер");
            invoke_id(4958);invoke_id(4960);invoke_id(4959);invoke_id(4965);invoke_name(L"Готово · 1");invoke_id(4961);
            if(!until([&]{return pool_label(4978,L"Режим: Основной → резервы");}))throw std::runtime_error("Card ordinary mode missing");
            invoke_id(4976);if(!until([&]{return pool_label(4978,L"Режим: 360 мин TCP");}))throw std::runtime_error("Card timed selector missing");
            invoke_id(4977);if(!until([&]{return pool_label(4978,L"Режим: Рейтинг TCP");}))throw std::runtime_error("Card score selector missing");
            snapshot(hwnd,evidence/L"13-card-score-selection.png");invoke_name(L"Сохранить карточку");
            if(!until([&]{auto control=child(hwnd,272);if(!control)return false;wchar_t buffer[512]{};DWORD_PTR count=0;return SendMessageTimeoutW(control,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&count)&&std::wstring(buffer)==L"Карточка сохранена";}))throw std::runtime_error("Card score policy was not saved");

            invoke_id(181);
            if(!until([&]{return child(hwnd,271)!=nullptr&&child(hwnd,10)!=nullptr;}))throw std::runtime_error("Distinct profile scan view missing");
            snapshot(hwnd,evidence/L"14-profile-scanner.png");
            invoke_id(5303);if(!until([&]{return child(hwnd,5310)&&!child(hwnd,271);}))throw std::runtime_error("Server library not independent of scanner");
            invoke_name(L"Добавить профиль");if(!until([&]{return child(hwnd,5311)&&child(hwnd,10);}))throw std::runtime_error("Secure add server form missing");
            {DWORD_PTR got=0;const wchar_t* link=L"socks5://127.0.0.1:3133";if(!SendMessageTimeoutW(child(hwnd,10),WM_SETTEXT,0,reinterpret_cast<LPARAM>(link),SMTO_ABORTIFHUNG,1000,&got)||!got)throw std::runtime_error("New server input failed");}
            invoke_id(5311);
            if(!until([&]{return child(hwnd,5310)&&!child(hwnd,5311);}))throw std::runtime_error("Added server did not return to library");
            {Ptr<IUIAutomationElement> page;check(automation->ElementFromHandle(hwnd,page.put()),"server library");VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(L"socks5 · 127.0.0.1:3133");Ptr<IUIAutomationCondition> cond;check(automation->CreatePropertyCondition(UIA_NamePropertyId,v,cond.put()),"new server label");VariantClear(&v);Ptr<IUIAutomationElement> item;check(page->FindFirst(TreeScope_Descendants,cond.p,item.put()),"new server");if(!item.p)throw std::runtime_error("Newly saved server absent from library");}
            snapshot(hwnd,evidence/L"14-server-library-added.png");
            invoke_id(100);
        }
        for(int tab=0;tab<4;++tab) {
            invoke_id(100+tab);std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if(child(hwnd,25710)){try{snapshot(hwnd,evidence/(L"stale-routing-check-"+std::to_wstring(tab)+L".png"));}catch(...){}throw std::runtime_error("Routing selected-check HWND leaked outside its workspace: tab "+std::to_string(tab));}
            snapshot(hwnd,evidence/(L"0"+std::to_wstring(tab+1)+L"-screen.png"));
        }
        SetWindowPos(hwnd,HWND_TOP,10,10,680,550,SWP_SHOWWINDOW);
        for(int tab=0;tab<4;++tab) {
            invoke_id(100+tab);std::this_thread::sleep_for(std::chrono::milliseconds(200));
            HWND viewport=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);
            if(!viewport)throw std::runtime_error("Dashboard viewport missing");
            RECT area{};GetClientRect(viewport,&area);
            for(HWND control=GetWindow(viewport,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)) {
                if(!IsWindowVisible(control))continue;
                RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);
                if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1)){
                    wchar_t cls[64]{};GetClassNameW(control,cls,64);std::cerr<<"Compact overflow tab="<<tab<<" id="<<GetDlgCtrlID(control)<<" class="<<contour::utf8(std::wstring(cls))<<" rect="<<r.left<<","<<r.top<<","<<r.right<<","<<r.bottom<<" client="<<area.right<<"x"<<area.bottom<<"\n";try{snapshot(hwnd,evidence/(L"compact-overflow-"+std::to_wstring(tab)+L".png"));}catch(...){}throw std::runtime_error("Compact dashboard control overflows horizontally");}

            }
            snapshot(hwnd,evidence/(L"compact-"+std::to_wstring(tab+1)+L".png"));
        }
        SetWindowPos(hwnd,HWND_TOP,10,10,1069,650,SWP_SHOWWINDOW);
        invoke_id(100);std::this_thread::sleep_for(std::chrono::milliseconds(200));
        {Ptr<IUIAutomationElement> input;check(automation->ElementFromHandle(child(hwnd,10),input.put()),"quick input");
        Ptr<IUIAutomationValuePattern> value;check(input->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())),"quick Value");
        auto text=SysAllocString(L"localhost");auto result=value->SetValue(text);SysFreeString(text);check(result,"set bare host");}
        invoke_name(L"Открыть");
        if(!until([&]{return child(hwnd,14)!=nullptr;}))throw std::runtime_error("Bare host did not navigate to consent preview");
        if(read_edit(10)!=L"https://localhost/")throw std::runtime_error("Bare host was not normalized to HTTPS");
        invoke_name(L"Назад");std::this_thread::sleep_for(std::chrono::milliseconds(150));
        {Ptr<IUIAutomationElement> input;check(automation->ElementFromHandle(child(hwnd,10),input.put()),"quick input after back");
        Ptr<IUIAutomationValuePattern> value;check(input->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())),"quick value after back");
        auto empty=SysAllocString(L"");auto result=value->SetValue(empty);SysFreeString(empty);check(result,"reset quick address");}
        invoke_id(103);std::this_thread::sleep_for(std::chrono::milliseconds(150));
        invoke_name(L"Новый проект");
        if(!until([&]{return child(hwnd,13)!=nullptr;}))throw std::runtime_error("New project form missing");
        {Ptr<IUIAutomationElement> control;check(automation->ElementFromHandle(child(hwnd,13),control.put()),"project name element");Ptr<IUIAutomationValuePattern> pattern;check(control->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(pattern.put())),"project Value");auto name=SysAllocString(L"CI project");auto result=pattern->SetValue(name);SysFreeString(name);check(result,"set project name");}
        invoke_name(L"Создать проект");std::this_thread::sleep_for(std::chrono::milliseconds(200));
        invoke_id(100);std::this_thread::sleep_for(std::chrono::milliseconds(200));
        auto edit=child(hwnd,10);Ptr<IUIAutomationElement> input;check(automation->ElementFromHandle(edit,input.put()),"input element");
        Ptr<IUIAutomationValuePattern> value;check(input->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())),"input Value pattern");
        std::string url=fixture.url();std::wstring target(url.begin(),url.end());auto target_bstr=SysAllocString(target.c_str());auto set_result=value->SetValue(target_bstr);SysFreeString(target_bstr);check(set_result,"set target");
        invoke_id(101);std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if(!read_edit(10).empty())throw std::runtime_error("Overview input leaked into tools search");
        invoke_id(100);std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if(read_edit(10)!=target)throw std::runtime_error("Overview input was lost after root switch");
        // The first root's Open button is located by its accessible Name and type.
        Ptr<IUIAutomationElement> root;check(automation->ElementFromHandle(hwnd,root.put()),"root");
        VARIANT name;VariantInit(&name);name.vt=VT_BSTR;name.bstrVal=SysAllocString(L"Открыть");Ptr<IUIAutomationCondition> byname;
        check(automation->CreatePropertyCondition(UIA_NamePropertyId,name,byname.put()),"Name condition");VariantClear(&name);
        Ptr<IUIAutomationElement> open;check(root->FindFirst(TreeScope_Descendants,byname.p,open.put()),"find Open");
        if(!open.p)throw std::runtime_error("Open button not exposed");
        Ptr<IUIAutomationInvokePattern> open_pattern;check(open->GetCurrentPatternAs(UIA_InvokePatternId,__uuidof(IUIAutomationInvokePattern),reinterpret_cast<void**>(open_pattern.put())),"Open Invoke");
        check(open_pattern->Invoke(),"open preview");
        if(!until([&]{return child(hwnd,14)!=nullptr;}))throw std::runtime_error("No preview ownership consent");
        Ptr<IUIAutomationElement> consent;check(automation->ElementFromHandle(child(hwnd,14),consent.put()),"consent");
        Ptr<IUIAutomationTogglePattern> toggle;check(consent->GetCurrentPatternAs(UIA_TogglePatternId,__uuidof(IUIAutomationTogglePattern),reinterpret_cast<void**>(toggle.put())),"consent Toggle");check(toggle->Toggle(),"confirm own loopback fixture");
        const auto parent_created=process_created(process.hProcess);std::atomic_size_t older_pid_entries{0};std::vector<ChildProcessObservation> before;
        if(!until([&]{before=active_children(process.dwProcessId,parent_created,&older_pid_entries);return before.empty();},5))throw std::runtime_error("Previously started UI module still live before diagnostic: "+child_observations(before));
        std::mutex observed_mutex;std::map<DWORD,ChildProcessObservation> observed_children;std::string observation_error;std::atomic_size_t process_samples{0};
        std::jthread child_watch([&](std::stop_token stop){while(!stop.stop_requested()){try{auto children=active_children(process.dwProcessId,parent_created,&older_pid_entries);{std::lock_guard lock(observed_mutex);for(auto& c:children)observed_children[c.pid]=std::move(c);}++process_samples;}catch(const std::exception& e){std::lock_guard lock(observed_mutex);observation_error=e.what();break;}std::this_thread::sleep_for(std::chrono::milliseconds(25));}});
        invoke_id(110);
        if(!until([&]{
            Ptr<IUIAutomationElement> page;automation->ElementFromHandle(hwnd,page.put());if(!page.p)return false;
            std::wstring actual_name;try{contour::Store saved(data,true);for(const auto& r:saved.reports())if(r.title=="Проверка сайта"&&r.state==contour::TaskState::completed&&r.target==contour::redact_url(url)){actual_name=contour::wide(r.title+" · completed · №"+std::to_string(r.id));break;}}catch(...){return false;}if(actual_name.empty())return false;
            VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(actual_name.c_str());Ptr<IUIAutomationCondition> condition;
            automation->CreatePropertyCondition(UIA_NamePropertyId,v,condition.put());VariantClear(&v);Ptr<IUIAutomationElement> result;
            page->FindFirst(TreeScope_Descendants,condition.p,result.put());return result.p!=nullptr;
        },20))throw std::runtime_error("GUI diagnostic did not complete");
        snapshot(hwnd,evidence/L"05-completed.png");
        invoke_name(L"Смотреть отчёт");
        if(!until([&]{return child(hwnd,407)!=nullptr;}))throw std::runtime_error("Structured report missing");
        snapshot(hwnd,evidence/L"06-structured-report.png");
        invoke_id(407);
        if(!until([&]{return child(hwnd,400)!=nullptr;}))throw std::runtime_error("In-app report missing");
        auto report=read_edit(400);if(report.find(L"HTTP [response]")==std::wstring::npos||report.find(L"Rule [pass]")==std::wstring::npos)throw std::runtime_error("Report has no verified HTTP/rule facts");
        snapshot(hwnd,evidence/L"06-report.png");
        child_watch.request_stop();child_watch.join();auto after=active_children(process.dwProcessId,parent_created,&older_pid_entries);std::vector<ChildProcessObservation> unexpected;{std::lock_guard lock(observed_mutex);for(auto& c:after)observed_children[c.pid]=std::move(c);for(auto& item:observed_children)unexpected.push_back(item.second);}
        std::ofstream child_receipt(evidence/L"diagnostic-process-receipt.txt");child_receipt<<"Precondition live children: "<<before.size()<<"\nDuring samples: "<<process_samples.load()<<"\nOlder PID-reuse snapshot entries excluded by lifetime: "<<older_pid_entries.load()<<"\nObserved live children: "<<child_observations(unexpected)<<"\nObservation error: "<<observation_error<<"\n";
        if(!observation_error.empty()||!process_samples.load())throw std::runtime_error("Diagnostic process observation incomplete: "+observation_error);
        if(!unexpected.empty())throw std::runtime_error("Diagnostic path unexpectedly launched a live child process: "+child_observations(unexpected));
        // Exercise the actual native shell in both approved expanded and compact layouts.
        // Heading receipt avoids racing a posted UIA click against destroyed and recreated HWNDs.
        const std::array<std::pair<int,const wchar_t*>,12> design_pages={{{100,L"Обзор сети"},{181,L"Сканер серверов"},{182,L"Маршрутизация"},{183,L"Smart DNS"},{184,L"Локальный шлюз · ByeDPI"},{185,L"Диагностика сети"},{186,L"Моя сеть"},{187,L"Браузер и приватные сети"},{101,L"Инструменты"},{102,L"Задачи"},{103,L"Данные и проекты"},{190,L"Настройки"}}};
        auto heading=[&](const wchar_t* expected){auto ctl=child(hwnd,5370);if(!ctl)return false;wchar_t name[160]{};DWORD_PTR count=0;return SendMessageTimeoutW(ctl,WM_GETTEXT,160,reinterpret_cast<LPARAM>(name),SMTO_ABORTIFHUNG,1000,&count)&&std::wstring(name)==expected;};
        { // Isolated CI screenshot configuration: real rules, no invented health or production traffic.
            contour::Store fixture(data);for(const auto& card:contour::routing_cards(fixture))contour::delete_routing_card(fixture,card.id);
            const std::array<std::pair<std::string,std::vector<std::string>>,5> rows={{{"ChatGPT",{"chatgpt.com","oaistatic.com","openai.com","oaiusercontent.com"}},{"Claude",{"claude.ai","anthropic.com"}},{"YouTube",{"youtube.com","googlevideo.com","ytimg.com","youtu.be","youtube-nocookie.com"}},{"RuTube",{"rutube.ru","rutube.video"}},{"Telegram",{"telegram.org","t.me"}}}};
            const auto profiles=contour::saved_profiles(fixture);
            for(std::size_t n=0;n<rows.size();++n){contour::RoutingCard card;card.name=rows[n].first;card.domains=rows[n].second;card.mode=n<2?contour::CardMode::smart_dns:n==2?contour::CardMode::dpi:n==3?contour::CardMode::direct:contour::CardMode::server;card.provider_id=n==0?"dns-ai":n==1?"geohide-eu":"";if(n==4){if(!profiles.empty())card.profile_id=profiles.front().id;else card.mode=contour::CardMode::blocked;}card.enabled=n!=4;contour::save_routing_card(fixture,card);}
            std::cout<<"Design screenshot fixture: five configured rules, no reachability or live traffic injected.\n";
        }
        CiReferenceDisplay reference_display;std::ofstream geometry_receipt(evidence/L"design-geometry.txt");geometry_receipt<<"Actual HWND measurements; no synthetic resize or DPI claim.\n";
        const std::array<std::string_view,15> expected_dns_ids={"dns-ai","geohide-eu","geohide-us","comss-one","xbox-dns","malw-link","malw-link-cloudflare","bezmezhau","geodema","webshift","magicdns-ru","magicdns","magicdns-alt","dagami","dagami-test"};
        struct NativeDnsItem{std::wstring name;int image=-1;HWND list=nullptr;};
        auto actual_provider_marks=[&](HWND view,bool){auto list=child(hwnd,25720);if(!list||GetParent(list)!=view)return std::vector<std::pair<NativeDnsItem,RECT>>{};wchar_t cls[64]{};GetClassNameW(list,cls,64);DWORD pid=0;GetWindowThreadProcessId(list,&pid);if(std::wstring(cls)!=WC_LISTVIEWW||pid!=process.dwProcessId)throw std::runtime_error("DNS catalog not actual owned native ListView");
            DWORD_PTR image_list=0,count=0;if(!SendMessageTimeoutW(list,LVM_GETIMAGELIST,LVSIL_SMALL,0,SMTO_ABORTIFHUNG,1000,&image_list)||!image_list||reinterpret_cast<UINT_PTR>(GetPropW(list,L"Contour.NativeDnsIcons"))!=11||!SendMessageTimeoutW(list,LVM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,1000,&count)||count>15)throw std::runtime_error("Native DNS image list or actual rows unavailable");
            struct Remote{HANDLE process;void* p;~Remote(){if(p)VirtualFreeEx(process,p,0,MEM_RELEASE);}} memory{process.hProcess,VirtualAllocEx(process.hProcess,nullptr,sizeof(LVITEMW)+512*sizeof(wchar_t),MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)};if(!memory.p)throw std::runtime_error("Owned native list read buffer unavailable");auto* remote_text=reinterpret_cast<wchar_t*>(static_cast<unsigned char*>(memory.p)+sizeof(LVITEMW));std::vector<std::pair<NativeDnsItem,RECT>> out;
            auto write=[&](const void* value,std::size_t bytes){SIZE_T done=0;if(!WriteProcessMemory(process.hProcess,memory.p,value,bytes,&done)||done!=bytes)throw std::runtime_error("Owned ListView query preparation failed");};auto read=[&](const void* remote,void* value,std::size_t bytes){SIZE_T done=0;if(!ReadProcessMemory(process.hProcess,remote,value,bytes,&done)||done!=bytes)throw std::runtime_error("Owned native ListView receipt read failed");};
            for(int n=0;n<static_cast<int>(count);++n){LVITEMW item{};item.mask=LVIF_TEXT|LVIF_IMAGE;item.iItem=n;item.pszText=remote_text;item.cchTextMax=512;write(&item,sizeof(item));DWORD_PTR result=0;if(!SendMessageTimeoutW(list,LVM_GETITEMW,0,reinterpret_cast<LPARAM>(memory.p),SMTO_ABORTIFHUNG,1000,&result)||!result)throw std::runtime_error("Actual DNS ListView item unavailable");read(memory.p,&item,sizeof(item));wchar_t name[512]{};read(remote_text,name,sizeof(name));name[511]=0;RECT row{LVIR_BOUNDS,0,0,0};write(&row,sizeof(row));if(!SendMessageTimeoutW(list,LVM_GETITEMRECT,n,reinterpret_cast<LPARAM>(memory.p),SMTO_ABORTIFHUNG,1000,&result)||!result)throw std::runtime_error("Actual DNS ListView row rectangle missing");read(memory.p,&row,sizeof(row));RECT icon{LVIR_ICON,0,0,0};write(&icon,sizeof(icon));if(!SendMessageTimeoutW(list,LVM_GETITEMRECT,n,reinterpret_cast<LPARAM>(memory.p),SMTO_ABORTIFHUNG,1000,&result)||!result)throw std::runtime_error("Actual native DNS icon rectangle unavailable");read(memory.p,&icon,sizeof(icon));if(icon.right-icon.left<16||icon.bottom-icon.top<16||std::abs((icon.top+icon.bottom)-(row.top+row.bottom))>4)throw std::runtime_error("Actual native provider icon size/row center differs");MapWindowPoints(list,view,reinterpret_cast<POINT*>(&row),2);if(row.bottom-row.top<16)throw std::runtime_error("Actual DNS native row too small");out.push_back({{std::wstring(name),item.iImage,list},row});}return out;};
        const std::array<std::wstring_view,15> expected_dns_names={L"DNS-AI",L"GeoHide EU",L"GeoHide US",L"Comss.one DNS",L"Xbox DNS",L"dns.malw.link",L"dns.malw.link · Cloudflare Gateway",L"Bezmezhau DNS",L"Geodema DNS",L"WebShift DNS",L"MagicDNS · резерв RU",L"MagicDNS",L"MagicDNS · альтернативный",L"Dagami DNS",L"Dagami · резервный"};
        auto verify_provider_mark=[&](const NativeDnsItem& item,std::size_t index){if(index>=expected_dns_ids.size()||item.image!=static_cast<int>(contour::dns_provider_mark(expected_dns_ids[index]))||item.name!=expected_dns_names[index])throw std::runtime_error("Actual native DNS glyph/image/name differs from registry order at "+std::to_string(index));Ptr<IUIAutomationElement> table;check(automation->ElementFromHandle(item.list,table.put()),"native DNS table");VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(item.name.c_str());Ptr<IUIAutomationCondition> condition;check(automation->CreatePropertyCondition(UIA_NamePropertyId,v,condition.put()),"provider accessible name");VariantClear(&v);Ptr<IUIAutomationElement> row;check(table->FindFirst(TreeScope_Descendants,condition.p,row.put()),"provider accessible row");if(!row.p)throw std::runtime_error("Actual accessible native DNS provider name absent at "+std::to_string(index));};
        auto capture_wide_dns_pages=[&](HWND view){std::size_t seen=0;for(int page=0;page<10;++page){auto icons=actual_provider_marks(view,true);if(icons.empty())throw std::runtime_error("Real DNS catalog provider glyphs absent");for(auto [ctl,rect]:icons)verify_provider_mark(ctl,seen++);snapshot(hwnd,evidence/(L"dns-provider-max90-page-"+std::to_wstring(page+1)+L".png"));auto next=child(hwnd,5413);if(!next||!IsWindowEnabled(next))break;auto text=[&]{wchar_t out[128]{};DWORD_PTR got=0;if(auto ctl=child(hwnd,5412))SendMessageTimeoutW(ctl,WM_GETTEXT,128,reinterpret_cast<LPARAM>(out),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(out);};auto before=text();invoke_id(5413);if(!until([&]{auto after=text();return !after.empty()&&after!=before;}))throw std::runtime_error("DNS catalog pagination not advanced");}if(seen!=expected_dns_ids.size())throw std::runtime_error("Not all 15 real DNS provider glyphs captured at 90%");geometry_receipt<<"DNS icons expanded90 actual visible provider rows "<<seen<<" (all registry entries, no letters)\n";};
        auto verify_dns_region_filter=[&](HWND view){const std::array<std::pair<std::wstring_view,std::size_t>,8> expected={{{L"RU осн.",1},{L"EU",1},{L"US",1},{L"Не определён",8},{L"Anycast",1},{L"RU-релей",1},{L"DE + FI",2},{L"Все",15}}};auto text=[&](int id){wchar_t value[256]{};DWORD_PTR got=0;if(auto ctl=child(hwnd,id))SendMessageTimeoutW(ctl,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(value);};
            for(auto [region,count]:expected){const auto wanted=L"Регион каталога: "+std::wstring(region),total=L"провайдеров "+std::to_wstring(count);invoke_id(25440);if(!until([&]{return text(25440)==wanted&&text(5412).find(total)!=std::wstring::npos;}))throw std::runtime_error("Actual DNS region filter differs: "+contour::utf8(wanted)+" / "+contour::utf8(text(5412)));auto icons=actual_provider_marks(view,true);if(icons.empty()||icons.size()>count)throw std::runtime_error("Actual DNS region filtered icon count invalid");}
            geometry_receipt<<"Actual DNS region filter: RU primary 1, EU 1, US 1, unknown 8, Anycast 1, RU relay 1, DE+FI 2, all 15; no network requests.\n";};
        auto capture_compact_dns_pages=[&](HWND view){std::size_t seen=0;for(int page=0;page<10;++page){auto icons=actual_provider_marks(view,false);if(icons.empty())throw std::runtime_error("Compact native DNS provider rows absent");RECT viewport{};GetClientRect(view,&viewport);for(const auto& [item,row]:icons){verify_provider_mark(item,seen++);if(row.top<0||row.bottom>viewport.bottom+1)throw std::runtime_error("Compact native DNS provider row not visible in page");}snapshot(hwnd,evidence/(L"dns-provider-compact90-scroll-"+std::to_wstring(page+1)+L".png"));auto next=child(hwnd,5413);if(!next||!IsWindowEnabled(next))break;auto page_text=[&]{wchar_t out[128]{};DWORD_PTR got=0;if(auto ctl=child(hwnd,5412))SendMessageTimeoutW(ctl,WM_GETTEXT,128,reinterpret_cast<LPARAM>(out),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(out);};auto before=page_text();invoke_id(5413);if(!until([&]{auto after=page_text();return !after.empty()&&after!=before;}))throw std::runtime_error("Compact actual native DNS pagination failed");}if(seen!=expected_dns_ids.size())throw std::runtime_error("Compact native DNS pages failed to show all provider glyphs");geometry_receipt<<"DNS native icons compact90 actual visible provider rows "<<seen<<" (all registry entries, image-list family indices, no letters)\n";};
        bool native_route_action_tested=false;
        auto verify_native_routes=[&](HWND view,const std::string& scenario){HWND list=nullptr;if(!until([&]{list=child(hwnd,25694);DWORD_PTR count=0;return list&&GetParent(list)==view&&child(hwnd,25695)&&child(hwnd,25697)&&SendMessageTimeoutW(list,LVM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,1000,&count)&&count==5;}))throw std::runtime_error("Native routing table and selected controls not ready");wchar_t cls[64]{};GetClassNameW(list,cls,64);if(std::wstring(cls)!=WC_LISTVIEWW)throw std::runtime_error("Routing table not native ListView");DWORD_PTR count=0,header=0,columns=0;if(!SendMessageTimeoutW(list,LVM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,1000,&count)||count!=5||!SendMessageTimeoutW(list,LVM_GETHEADER,0,0,SMTO_ABORTIFHUNG,1000,&header)||!header||!SendMessageTimeoutW(reinterpret_cast<HWND>(header),HDM_GETITEMCOUNT,0,0,SMTO_ABORTIFHUNG,1000,&columns)||columns!=5)throw std::runtime_error("Native routing table row/column count differs");Ptr<IUIAutomationElement> root;check(automation->ElementFromHandle(list,root.put()),"native routing table accessibility");std::vector<RECT> row_bounds;int visible=0;for(const wchar_t* name:{L"ChatGPT",L"Claude",L"YouTube",L"RuTube",L"Telegram"}){VARIANT property;VariantInit(&property);property.vt=VT_BSTR;property.bstrVal=SysAllocString(name);Ptr<IUIAutomationCondition> condition;check(automation->CreatePropertyCondition(UIA_NamePropertyId,property,condition.put()),"native routing row name");VariantClear(&property);Ptr<IUIAutomationElement> row;check(root->FindFirst(TreeScope_Descendants,condition.p,row.put()),"native route row");if(!row.p)throw std::runtime_error("Actual accessible native routing row missing");RECT bounds{};check(row->get_CurrentBoundingRectangle(&bounds),"native routing row rectangle");if(bounds.bottom>bounds.top){row_bounds.push_back(bounds);++visible;}if(std::wstring(name)==L"Claude"){Ptr<IUIAutomationSelectionItemPattern> selection;check(row->GetCurrentPatternAs(UIA_SelectionItemPatternId,__uuidof(IUIAutomationSelectionItemPattern),reinterpret_cast<void**>(selection.put())),"native route selection");if(!selection.p)throw std::runtime_error("Native route selection unavailable");check(selection->Select(),"select actual Claude row");if(!until([&]{auto detail=child(hwnd,25695);wchar_t value[128]{};DWORD_PTR got=0;return detail&&SendMessageTimeoutW(detail,WM_GETTEXT,128,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(value)==L"Claude";}))throw std::runtime_error("Native selection did not update selected card details");if(!native_route_action_tested){auto enabled=[&](bool expected){contour::Store fixture(data);for(const auto& card:contour::routing_cards(fixture))if(card.name=="Claude")return card.enabled==expected;return false;};auto receipt=[&](bool expected){if(!enabled(expected)||child(hwnd,25694)!=list)return false;wchar_t verb[64]{};DWORD_PTR got=0,row=0,state=0;auto action=child(hwnd,25697);return action&&SendMessageTimeoutW(action,WM_GETTEXT,64,reinterpret_cast<LPARAM>(verb),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(verb)==(expected?L"Выключить":L"Включить")&&SendMessageTimeoutW(list,LVM_GETNEXTITEM,static_cast<WPARAM>(-1),LVNI_SELECTED,SMTO_ABORTIFHUNG,1000,&row)&&static_cast<LRESULT>(row)>=0&&SendMessageTimeoutW(list,LVM_GETITEMSTATE,row,LVIS_STATEIMAGEMASK,SMTO_ABORTIFHUNG,1000,&state)&&((state&LVIS_STATEIMAGEMASK)>>12)==(expected?2u:1u);};if(!receipt(true))throw std::runtime_error("Owned Claude rule baseline differs");invoke_id(25697);if(!until([&]{return receipt(false);}))throw std::runtime_error("Selected native route disable failed or table recreated");invoke_id(25697);if(!until([&]{return receipt(true);}))throw std::runtime_error("Selected native route restore failed or table recreated");native_route_action_tested=true;}}}
            std::sort(row_bounds.begin(),row_bounds.end(),[](RECT a,RECT b){return a.top<b.top;});for(std::size_t n=1;n<row_bounds.size();++n)if(row_bounds[n].top<row_bounds[n-1].bottom-2)throw std::runtime_error("Native routing rows overlap");if(!visible)throw std::runtime_error("No actual native routing row rectangle visible");geometry_receipt<<"Native Routing "<<scenario<<" 5 saved rows/5 columns, accessible exact Claude selection, actual nonoverlapping visible rows "<<visible<<"\n";};
        auto check_row_centers=[&](HWND view,int page,const std::string& scenario,std::size_t minimum=0){std::map<UINT_PTR,std::vector<RECT>> rows,stacks;for(auto ctl=GetWindow(view,GW_CHILD);ctl;ctl=GetWindow(ctl,GW_HWNDNEXT)){if(!IsWindowVisible(ctl))continue;const auto row=reinterpret_cast<UINT_PTR>(GetPropW(ctl,L"Contour.RowCenter")),stack=reinterpret_cast<UINT_PTR>(GetPropW(ctl,L"Contour.RowStack"));if(!row&&!stack)continue;RECT box{};if(!GetWindowRect(ctl,&box)||box.bottom<=box.top)throw std::runtime_error("Aligned row native rectangle missing");if(row)rows[row].push_back(box);if(stack)stacks[stack].push_back(box);}
            if(rows.size()<minimum)throw std::runtime_error("Mandatory actual aligned rows absent: page "+std::to_string(page)+" "+scenario+" groups "+std::to_string(rows.size()));int max_error_twice=0;std::size_t cells=0;for(const auto& [id,boxes]:rows){if(boxes.size()<2)throw std::runtime_error("Aligned row has fewer than two actual controls");const auto center=boxes.front().top+boxes.front().bottom;for(const auto& box:boxes){max_error_twice=std::max(max_error_twice,std::abs(static_cast<int>(box.top+box.bottom-center)));++cells;}}
            for(const auto& [id,boxes]:stacks){if(boxes.size()!=2||!rows.contains(id/2))throw std::runtime_error("Two-line row group incomplete");auto a=boxes.front(),b=boxes.back();if(a.top>b.top)std::swap(a,b);if(a.bottom>b.top+1)throw std::runtime_error("Two-line row text boxes overlap");const auto& reference=rows.at(id/2).front();max_error_twice=std::max(max_error_twice,std::abs(static_cast<int>(a.top+b.bottom-reference.top-reference.bottom)));cells+=boxes.size();}
            geometry_receipt<<"Row centers "<<scenario<<" page "<<page<<" groups "<<rows.size()<<" text stacks "<<stacks.size()<<" actual controls "<<cells<<" maximum deviation px "<<max_error_twice*.5<<"\n";if(max_error_twice>4)throw std::runtime_error("Actual row center drift exceeds 2 physical px: page "+std::to_string(page)+" "+scenario+" drift "+std::to_string(max_error_twice*.5));};
        for(bool compact:{false,true}){
            SetWindowPos(hwnd,HWND_TOP,10,10,compact?680:1586,compact?550:992,SWP_SHOWWINDOW);
            for(std::size_t i=0;i<design_pages.size();++i){
                auto [id,title]=design_pages[i];invoke_id(id);
                if(!until([&]{return heading(title);}))throw std::runtime_error("Unified design page did not open: "+std::to_string(id));
                // Overview may retain the previous diagnostic draft as intended; return to its actual root for the screen capture.
                if(id==100&&!child(hwnd,5352)){invoke_name(L"Назад");if(!until([&]{return child(hwnd,5352)!=nullptr;}))throw std::runtime_error("Measured overview chart missing");}
                if(id==190&&(!child(hwnd,5361)||!child(hwnd,5363)||!child(hwnd,5367)))throw std::runtime_error("Native integrated settings controls missing");
                if(id==182&&!child(hwnd,5360))throw std::runtime_error("Explicit default traffic row missing");
                if(id==184&&(!child(hwnd,5340)||!child(hwnd,5344)||!child(hwnd,274)))throw std::runtime_error("Native DPI workspace tabs/status absent");
                HWND viewport=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);
                if(!viewport)throw std::runtime_error("Unified design viewport missing");RECT area{};GetClientRect(viewport,&area);check_row_centers(hwnd,id,compact?"reference compact shell":"reference expanded shell",2);check_row_centers(viewport,id,compact?"reference compact":"reference expanded",id==183&&child(hwnd,5410)&&!child(hwnd,25720)?2:id==181&&child(hwnd,5383)&&!child(hwnd,5432)?1:0);if(id==182)verify_native_routes(viewport,compact?"compact":"expanded");
                for(HWND control=GetWindow(viewport,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){
                    if(!IsWindowVisible(control))continue;RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);
                    if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1))throw std::runtime_error("Unified screen horizontal overflow: "+std::to_string(id));
                }
                // Reference composition, not merely same colors. Actual native HWND landmarks
                // must exist in the expected side-by-side or top-to-bottom arrangement.
                if(!compact){
                    RECT actual{};GetWindowRect(hwnd,&actual);auto dpi_fn=reinterpret_cast<UINT(WINAPI*)(HWND)>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow"));auto dc=GetDC(hwnd);const int dpi=dpi_fn?static_cast<int>(dpi_fn(hwnd)):GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(hwnd,dc);geometry_receipt<<"Requested reference 1586x992; actual window "<<actual.right-actual.left<<"x"<<actual.bottom-actual.top<<" DPI "<<dpi<<" viewport "<<area.right<<"x"<<area.bottom<<" page "<<id<<"\n";
                    if(area.right<730)throw std::runtime_error("Expanded reference viewport too narrow for mandatory landmarks: "+std::to_string(area.right));
                    auto bounds=[&](int key){auto ctl=child(hwnd,key);if(!ctl)throw std::runtime_error("Approved layout landmark absent: "+std::to_string(key));RECT r{};GetWindowRect(ctl,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);return r;};
                    auto right=[&](int a,int b){auto x=bounds(a),y=bounds(b);if(y.left<x.right-4)throw std::runtime_error("Approved right panel not beside main panel: "+std::to_string(id));};
                    auto below=[&](int a,int b){auto x=bounds(a),y=bounds(b);if(y.top<x.bottom-4)throw std::runtime_error("Approved lower panel not below main panel: "+std::to_string(id));};
                    if(id==100){right(5352,5381);wchar_t metric[128]{};DWORD_PTR got=0;auto field=child(hwnd,25202);if(!field||!SendMessageTimeoutW(field,WM_GETTEXT,128,reinterpret_cast<LPARAM>(metric),SMTO_ABORTIFHUNG,1000,&got)||std::wstring(metric)!=L"Правила настроены")throw std::runtime_error("Idle overview mislabels configured routes as active");}
                    if(id==181){right(5383,5384);if(!child(hwnd,25210)||!child(hwnd,25211)||!child(hwnd,25212)||!child(hwnd,25213)||!child(hwnd,25214)||!IsWindowEnabled(child(hwnd,25214)))throw std::runtime_error("Selected profile stage receipts and explicit check absent");for(int field:{25210,25211,25212,25213}){wchar_t text[128]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(child(hwnd,field),WM_GETTEXT,128,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)||std::wstring(text)!=L"Не измерено")throw std::runtime_error("Unmeasured scanned profile stage was invented");}}
                    if(id==182){below(5382,5360);if(!child(hwnd,25001)||!child(hwnd,25002)||!child(hwnd,25003)||!child(hwnd,25005)||!child(hwnd,25006)||!child(hwnd,25007))throw std::runtime_error("Reference live route header missing");auto header_text=[&](int id){wchar_t b[512]{};DWORD_PTR got=0;if(auto ctl=child(hwnd,id))SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(b);};if(header_text(25001).find(L"—")==std::wstring::npos||header_text(25002).find(L"—")==std::wstring::npos||header_text(25005).find(L"выключен")==std::wstring::npos)throw std::runtime_error("Inactive owned routing fixture has invented header traffic");}
                    if(id==183){if(!child(hwnd,25200)||child(hwnd,25003))throw std::runtime_error("Smart DNS dedicated local-gateway reference header missing");wchar_t dns_header[128]{};DWORD_PTR result=0;SendMessageTimeoutW(child(hwnd,25200),WM_GETTEXT,128,reinterpret_cast<LPARAM>(dns_header),SMTO_ABORTIFHUNG,1000,&result);if(std::wstring(dns_header).find(L"Локальный Smart DNS: выключен")==std::wstring::npos)throw std::runtime_error("Inactive DNS reference header invented listener");invoke_id(5322);if(!until([&]{return child(hwnd,5385)&&child(hwnd,5386);}))throw std::runtime_error("Comparison landmarks absent");below(5385,5386);}
                    if(id==184){below(5387,5388);for(int field:{25230,25231,25232}){auto status=child(hwnd,field);wchar_t value[128]{};DWORD_PTR got=0;if(!status||!SendMessageTimeoutW(status,WM_GETTEXT,128,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got)||std::wstring(value)!=L"Не измерено")throw std::runtime_error("Unmeasured active DPI service invented a result");}}
                    if(id==185)below(5389,5390);
                    if(id==186){right(5391,5392);if(!child(hwnd,25040)||!child(hwnd,25041)||IsWindowEnabled(child(hwnd,25040))!=IsWindowEnabled(child(hwnd,25041)))throw std::runtime_error("LAN preferred adapter selection and scan consent affordance inconsistent");}
                    if(id==187){right(5393,5394);for(int field:{25250,25251,25252})if(!child(hwnd,field)||!IsWindowEnabled(child(hwnd,field)))throw std::runtime_error("Ordinary browser history/favorites controls missing");wchar_t caption[128]{};DWORD_PTR got=0;if(!SendMessageTimeoutW(child(hwnd,25250),WM_GETTEXT,128,reinterpret_cast<LPARAM>(caption),SMTO_ABORTIFHUNG,1000,&got)||std::wstring(caption)!=L"История обычного веба: выкл.")throw std::runtime_error("History privacy preference did not default off");}
                    if(id==101)right(5395,5396);
                    if(id==102){right(5397,5398);if(!child(hwnd,25290)||!IsWindowEnabled(child(hwnd,25290)))throw std::runtime_error("Task schedule entry point unavailable");}
                    if(id==103)right(5399,5400);
                    if(id==190){right(5401,5402);if(!child(hwnd,25420)||!child(hwnd,25427))throw std::runtime_error("Component audit/runtime controls missing");if(!child(hwnd,25020)||!child(hwnd,25021)||!IsWindowEnabled(child(hwnd,25020))||!IsWindowEnabled(child(hwnd,25021)))throw std::runtime_error("Reference settings route/DNS selection controls absent or unavailable");}
                }
                if(id==183&&!compact){snapshot(hwnd,evidence/L"design-expanded-dns-comparison.png");invoke_id(5323);if(!until([&]{return child(hwnd,5410);}))throw std::runtime_error("DNS catalog did not open");}
                snapshot(hwnd,evidence/((compact?std::wstring(L"design-compact-"):std::wstring(L"design-expanded-"))+std::to_wstring(i+1)+L".png"));
                if(id==190&&!compact){
                    DWORD_PTR audit_scroll=0;SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_BOTTOM,0),0,SMTO_ABORTIFHUNG,1000,&audit_scroll);if(!until([&]{auto ctl=child(hwnd,25420);if(!ctl)return false;RECT area{},box{};GetWindowRect(GetParent(ctl),&area);GetWindowRect(ctl,&box);return box.top>=area.top&&box.bottom<=area.bottom;}))throw std::runtime_error("Component audit button not reachable by scrolling");
                    invoke_id(25420);auto component_text=[&](int id){wchar_t value[256]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(value);};
                    if(!until([&]{for(int n=0;n<6;++n)if(component_text(25421+n).find(L"SHA-256 совпал")==std::wstring::npos)return false;auto audit=child(hwnd,25420);return audit&&IsWindowEnabled(audit)&&component_text(25427).starts_with(L"Runtime ");},30))throw std::runtime_error("Bundled component actual file checks or installed WebView2 version not confirmed");
                    DWORD_PTR moved=0;SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_BOTTOM,0),0,SMTO_ABORTIFHUNG,1000,&moved);snapshot(hwnd,evidence/L"design-settings-component-integrity.png");SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&moved);
                    std::ofstream(evidence/L"settings-component-integrity.txt")<<"All six bundled binary files actually matched compile-time SHA-256 pins using read-only audit; installed WebView2 runtime version detected. No module launch or network request by audit.\n";
                }

                if(id==181){
                    auto search_field=child(hwnd,13);DWORD_PTR result=0;const std::wstring query=L"contour-owned-nonexistent-profile-fixture";
                    if(!search_field||!child(hwnd,5430)||!child(hwnd,5431)||!SendMessageTimeoutW(search_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(query.c_str()),SMTO_ABORTIFHUNG,1000,&result))throw std::runtime_error("Reference scanner search controls unavailable");
                    invoke_id(5430);if(!until([&]{return child(hwnd,5432)!=nullptr&&child(hwnd,5431)!=nullptr;}))throw std::runtime_error("Scanner search did not filter actual saved profiles");
                    invoke_id(5431);if(!until([&]{return child(hwnd,13)&&!child(hwnd,5432);}))throw std::runtime_error("Scanner search reset did not restore saved profiles");
                    if(!until([&]{return child(hwnd,25450)&&IsWindowEnabled(child(hwnd,25450));},20))throw std::runtime_error("Async saved scanner rating load unavailable");for(int mode=1;mode<=3;++mode){invoke_id(25450);if(!until([&]{auto ctl=child(hwnd,25450);return ctl&&reinterpret_cast<UINT_PTR>(GetPropW(ctl,L"Contour.ScannerRatingMode"))==static_cast<UINT_PTR>(mode+1)&&(mode==2?child(hwnd,5432)!=nullptr:child(hwnd,5432)==nullptr);})) {auto ctl=child(hwnd,25450);std::cerr<<"Saved scanner actual rating mode="<<reinterpret_cast<UINT_PTR>(ctl?GetPropW(ctl,L"Contour.ScannerRatingMode"):nullptr)<<" expected="<<mode+1<<" compact="<<compact<<" empty="<<(child(hwnd,5432)!=nullptr)<<" enabled="<<(ctl&&IsWindowEnabled(ctl))<<"\n";throw std::runtime_error("Actual saved scanner rating filter mode missing");}}invoke_id(25450);if(!until([&]{return reinterpret_cast<UINT_PTR>(GetPropW(child(hwnd,25450),L"Contour.ScannerRatingMode"))==1;}))throw std::runtime_error("Scanner default sort not restored");
                    if(!read_edit(13).empty())throw std::runtime_error("Scanner search reset did not clear actual query");
                }
                if(id==102&&!compact){
                    LoopbackFixture owned_watch;const auto watch_url=owned_watch.url("/gated");const auto watch_input=contour::wide(watch_url);
                    invoke_id(25290);if(!until([&]{return child(hwnd,25291)!=nullptr;}))throw std::runtime_error("Existing scheduler not accessible from Tasks");
                    invoke_id(25291);if(!until([&]{return child(hwnd,10)&&child(hwnd,14);}))throw std::runtime_error("Owned schedule editor unavailable");
                    DWORD_PTR set=0;auto target_field=child(hwnd,10);if(!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(watch_input.c_str()),SMTO_ABORTIFHUNG,1000,&set))throw std::runtime_error("Owned schedule address input unavailable");
                    auto consent=child(hwnd,14);if(SendMessageW(consent,BM_GETCHECK,0,0)!=BST_CHECKED){Ptr<IUIAutomationElement> element;check(automation->ElementFromHandle(consent,element.put()),"schedule consent element");Ptr<IUIAutomationTogglePattern> toggle;check(element->GetCurrentPatternAs(UIA_TogglePatternId,__uuidof(IUIAutomationTogglePattern),reinterpret_cast<void**>(toggle.put())),"schedule consent toggle");check(toggle->Toggle(),"explicit owned periodic authorization");}
                    invoke_name(L"Добавить и включить");
                    auto persisted_watch=[&]()->std::optional<contour::SiteWatch>{try{contour::Store saved(data,true);auto rows=contour::site_watches_from_json(contour::read_protected_setting(saved,"site-watches-v1"));for(auto& item:rows)if(item.target==watch_url)return item;}catch(...){}return {};};
                    auto watch_failure=[&](const char* stage){auto saved=persisted_watch();std::cerr<<"Owned schedule "<<stage<<" requests="<<owned_watch.requests.load()<<" gate="<<owned_watch.gated_requests.load()<<" saved="<<bool(saved)<<" history="<<(saved?saved->history.size():0)<<" enabled="<<(saved&&saved->enabled)<<" run="<<(child(hwnd,25300)&&IsWindowEnabled(child(hwnd,25300)))<<" stop="<<(child(hwnd,25302)&&IsWindowEnabled(child(hwnd,25302)))<<"\n";if(saved&&!saved->history.empty()){const auto& x=saved->history.front();std::cerr<<"verdict="<<contour::status_name(x.verdict)<<" HTTP="<<x.http_code<<" ms="<<x.elapsed_ms<<" detail="<<x.detail<<"\n";}throw std::runtime_error(stage);};
                    if(!until([&]{auto saved=persisted_watch();auto stop=child(hwnd,25302);return saved&&saved->enabled&&saved->history.empty()&&owned_watch.gated_requests.load()==1&&stop&&IsWindowEnabled(stop);},3))watch_failure("Actual authorized first schedule did not reach owned gate");
                    owned_watch.release_gated=true;
                    if(!until([&]{auto saved=persisted_watch();auto run=child(hwnd,25300);return saved&&saved->enabled&&saved->history.size()==1&&saved->history.front().verdict==contour::PageStatus::success&&owned_watch.requests.load()==1&&run&&IsWindowEnabled(run);},20))watch_failure("Actual authorized schedule did not execute owned endpoint or return to Tasks");
                    invoke_id(25301);if(!until([&]{auto saved=persisted_watch();return saved&&!saved->enabled&&saved->history.size()==1;}))throw std::runtime_error("Owned schedule pause not persisted");
                    auto prior=persisted_watch();if(!prior||!until([&]{return contour::watch_now()>prior->last_attempt;},3))watch_failure("Actual scheduler clock did not advance");owned_watch.release_gated=false;invoke_id(25300);
                    if(!until([&]{auto saved=persisted_watch();auto stop=child(hwnd,25302);return saved&&prior&&saved->last_attempt>prior->last_attempt&&owned_watch.gated_requests.load()==2&&stop&&IsWindowEnabled(stop);},3))watch_failure("Manual exact owned watch did not reach active gate");
                    invoke_id(25302);if(!until([&]{auto run=child(hwnd,25300),stop=child(hwnd,25302);return run&&stop&&!IsWindowEnabled(run)&&!IsWindowEnabled(stop);},2))watch_failure("Exact manual watch stop did not enter cancellation before gate release");owned_watch.release_gated=true;if(!until([&]{auto saved=persisted_watch();auto run=child(hwnd,25300);return saved&&!saved->enabled&&saved->history.size()==1&&run&&IsWindowEnabled(run);},15))watch_failure("Cancelled owned watch persisted an unwanted result or remained active");
                    snapshot(hwnd,evidence/L"design-tasks-owned-schedule.png");
                    std::ofstream(evidence/L"tasks-schedule-owned.txt")<<"Actual owned scheduled HTTP success, explicit pause persisted, manual next generation actual request cancelled without another sample; paused state retained.\n";
                    invoke_id(25292);if(!until([&]{return child(hwnd,5397)&&child(hwnd,25290);}))throw std::runtime_error("Task journal did not return from scheduling");
                    std::optional<contour::Report> replay;std::size_t reports_before=0;{contour::Store saved(data,true);const auto reports=saved.reports();reports_before=reports.size();for(const auto& r:reports)if(r.title=="Диагностика блокировок"&&r.result=="success"){replay=r;break;}}
                    if(!replay)throw std::runtime_error("Actual diagnostic report for repeat missing");const auto plan=contour::task_replay(*replay);if(plan.kind!=contour::TaskReplayKind::blocking)throw std::runtime_error("Diagnostic replay classification differs");
                    const auto expected_identity=contour::wide("№"+std::to_string(replay->id)+" · "+replay->started);const auto row_name=contour::wide(replay->title+" · completed · №"+std::to_string(replay->id));
                    auto task_identity=[&]{wchar_t out[512]{};DWORD_PTR got=0;auto ctl=child(hwnd,25303);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(out),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(out);};
                    invoke_name(row_name.c_str());if(!until([&]{auto ctl=child(hwnd,25293);return task_identity()==expected_identity&&ctl&&IsWindowEnabled(ctl);}))throw std::runtime_error("Exact selected repeat action unavailable: report "+std::to_string(replay->id)+" actual identity="+contour::utf8(task_identity()));
                    invoke_id(25293);if(!until([&]{return child(hwnd,10)&&child(hwnd,14)&&read_edit(10)==contour::wide(plan.origin)&&SendMessageW(child(hwnd,14),BM_GETCHECK,0,0)==BST_UNCHECKED;})){auto actual=child(hwnd,10)?contour::utf8(read_edit(10)):"<missing>";auto consent=child(hwnd,14)?SendMessageW(child(hwnd,14),BM_GETCHECK,0,0):-1;std::size_t count=0;{contour::Store saved(data,true);count=saved.reports().size();}throw std::runtime_error("Historical exact repeat failed: report="+std::to_string(replay->id)+" expected="+plan.origin+" actual="+actual+" consent="+std::to_string(consent)+" count="+std::to_string(count)+" prior="+std::to_string(reports_before));}
                    {contour::Store saved(data,true);if(saved.reports().size()!=reports_before)throw std::runtime_error("Repeat silently executed a previous target");}
                    std::ofstream(evidence/L"tasks-repeat-safe.txt")<<"Actual diagnostic report replay opens origin-only editor with new unchecked consent, no job created or raw URL replayed.\n";
                }
                if(id==103){auto project_field=child(hwnd,10);DWORD_PTR result=0;std::wstring absent=L"contour-owned-project-not-present";if(!project_field||!child(hwnd,25010)||!child(hwnd,25011)||!SendMessageTimeoutW(project_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(absent.c_str()),SMTO_ABORTIFHUNG,1000,&result))throw std::runtime_error("Reference project search controls unavailable");invoke_id(25010);if(!until([&]{return child(hwnd,25012)&&child(hwnd,25011);}))throw std::runtime_error("Project search did not filter stored projects");invoke_id(25011);if(!until([&]{return child(hwnd,10)&&!child(hwnd,25012);})||!read_edit(10).empty())throw std::runtime_error("Project search reset did not restore actual projects");
                    if(!compact){
                        contour::StoreSummary counts;std::int64_t selected=0;{contour::Store saved(data,true);counts=saved.summary();selected=std::stoll(saved.get("selected-project","0"));}
                        auto field_text=[&](int id){wchar_t value[1024]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,1024,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(value);};
                        if(!until([&]{return field_text(25410).find(L"Проекты: "+std::to_wstring(counts.projects))!=std::wstring::npos&&field_text(25411).find(L"Записи отчётов: "+std::to_wstring(counts.report_rows))!=std::wstring::npos&&field_text(25412).find(std::to_wstring(counts.report_payload_bytes)+L" Б")!=std::wstring::npos;}))throw std::runtime_error("Data summary did not bind actual logical SQLite counts/bytes");
                        if(!selected||!child(hwnd,25413)||!IsWindowEnabled(child(hwnd,25413)))throw std::runtime_error("Selected project metadata export unavailable");
                        const auto output=evidence/L"owned-project-metadata.json";invoke_id(25413);HWND preview=nullptr;
                        if(!until([&]{struct C{DWORD pid;HWND result;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t title[128]{};GetWindowTextW(w,title,128);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(title)==L"Предпросмотр экспорта проекта"&&GetDlgItem(w,IDYES)){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));preview=c.result;return preview!=nullptr;}))throw std::runtime_error("Exact project export consent preview missing");
                        contour::Json expected_export;{contour::Store saved(data,true);expected_export=saved.project_export(selected);}
                        std::wstring observed_preview;EnumChildWindows(preview,[](HWND w,LPARAM p){wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)==L"Static"){std::wstring value(8192,L'\0');DWORD_PTR got=0;if(SendMessageTimeoutW(w,WM_GETTEXT,value.size(),reinterpret_cast<LPARAM>(value.data()),SMTO_ABORTIFHUNG,1000,&got)){value.resize(wcslen(value.c_str()));*reinterpret_cast<std::wstring*>(p)+=value;}}return TRUE;},reinterpret_cast<LPARAM>(&observed_preview));
                        auto expected_preview=contour::wide(expected_export.dump(2));std::erase(observed_preview,L'\r');std::erase(expected_preview,L'\r');if(observed_preview.find(L"могут быть чувствительными")==std::wstring::npos||observed_preview.find(expected_preview)==std::wstring::npos)throw std::runtime_error("Export preview omitted exact sanitized metadata or sensitivity warning");
                        auto yes=GetDlgItem(preview,IDYES);if(!yes||!PostMessageW(yes,BM_CLICK,0,0))throw std::runtime_error("Actual project preview confirmation button unavailable");HWND dialog=nullptr,filename=nullptr;
                        // The production Explorer dialog hook marks the actual native window
                        // only on CDN_INITDONE; resolve the live edit anew, never the closing preview.
                        if(!until([&]{struct C{DWORD pid;HWND dialog;HWND filename;};C found{process.dwProcessId,nullptr,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{},title[256]{};GetClassNameW(w,cls,64);GetWindowTextW(w,title,256);if(pid!=c->pid||!IsWindowVisible(w)||std::wstring(cls)!=L"#32770"||!GetPropW(w,L"Contour.ProjectSaveDialog")||!GetDlgItem(w,IDOK))return TRUE;
                            struct Child{HWND dialog;HWND filename;};Child fields{w,nullptr};EnumChildWindows(w,[](HWND edit,LPARAM p){auto* f=reinterpret_cast<Child*>(p);wchar_t cls[64]{};GetClassNameW(edit,cls,64);if(std::wstring(cls)!=L"Edit"||!IsWindowVisible(edit)||!IsWindowEnabled(edit))return TRUE;if(GetPropW(edit,L"Contour.ProjectSaveName")||GetDlgCtrlID(edit)==edt1){f->filename=edit;return FALSE;}for(auto parent=GetParent(edit);parent&&parent!=f->dialog;parent=GetParent(parent)){if(GetDlgCtrlID(parent)==cmb13){f->filename=edit;return FALSE;}}return TRUE;},reinterpret_cast<LPARAM>(&fields));if(!fields.filename)return TRUE;c->dialog=w;c->filename=fields.filename;return FALSE;},reinterpret_cast<LPARAM>(&found));dialog=found.dialog;filename=found.filename;return dialog&&filename&&IsWindow(dialog)&&IsWindow(filename);},15)){
                            struct Diagnostic{DWORD pid;HWND modal;};Diagnostic diag{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* f=reinterpret_cast<Diagnostic*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(pid!=f->pid||!IsWindowVisible(w))return TRUE;wchar_t cls[64]{},title[256]{};GetClassNameW(w,cls,64);GetWindowTextW(w,title,256);if(std::wstring(cls)==L"#32770")f->modal=w;std::cerr<<"Owned visible window "<<contour::utf8(cls)<<" title="<<contour::utf8(title)<<" hook="<<(GetPropW(w,L"Contour.ProjectSaveDialog")!=nullptr)<<"\n";EnumChildWindows(w,[](HWND child,LPARAM){wchar_t cls[64]{};GetClassNameW(child,cls,64);if(IsWindowVisible(child)){std::cerr<<" child class="<<contour::utf8(cls)<<" id="<<GetDlgCtrlID(child)<<" enabled="<<IsWindowEnabled(child)<<"\n";}return TRUE;},0);return TRUE;},reinterpret_cast<LPARAM>(&diag));if(diag.modal)try{snapshot(diag.modal,evidence/L"project-save-dialog-failure.png");}catch(...){}throw std::runtime_error("Actual hooked project export common dialog/filename not found");}
                        wchar_t actual_dialog_title[256]{};GetWindowTextW(dialog,actual_dialog_title,256);std::cout<<"Owned project Save dialog title="<<contour::utf8(actual_dialog_title)<<" actual filename control id="<<GetDlgCtrlID(filename)<<"\n";try{snapshot(dialog,evidence/L"project-save-dialog.png");}catch(const std::exception& e){std::cout<<"Save dialog screenshot unavailable: "<<e.what()<<"\n";}
                        DWORD_PTR setname=0;if(!SendMessageTimeoutW(filename,WM_SETTEXT,0,reinterpret_cast<LPARAM>(output.c_str()),SMTO_ABORTIFHUNG,1000,&setname)||!setname)throw std::runtime_error("Project export filename failed");
                        auto save_button=GetDlgItem(dialog,IDOK);if(!save_button||!PostMessageW(save_button,BM_CLICK,0,0))throw std::runtime_error("Actual project Save button unavailable");
                        if(!until([&]{return std::filesystem::is_regular_file(output)&&child(hwnd,25415);},15)){std::cerr<<"Owned project export output exists="<<std::filesystem::is_regular_file(output)<<" feedback="<<(child(hwnd,25415)!=nullptr)<<"\n";throw std::runtime_error("Project metadata file not exported");}
                        std::ifstream f(output,std::ios::binary);auto actual=contour::Json::parse(f);{contour::Store saved(data,true);if(actual!=saved.project_export(selected)||actual["format"]!="contour-project-metadata-v1"||actual.contains("settings")||actual.contains("source_key"))throw std::runtime_error("Project export differs from selected sanitized metadata");}
                        DWORD_PTR data_scroll=0;SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_BOTTOM,0),0,SMTO_ABORTIFHUNG,1000,&data_scroll);snapshot(hwnd,evidence/L"design-data-logical-summary.png");SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&data_scroll);
                        std::ofstream(evidence/L"data-summary-export-owned.txt")<<"Actual SQLite aggregate counts/payload bytes displayed; native Save dialog created exact selected redacted project-only metadata JSON; no settings/DPAPI/source key.\n";
                    }
                }
                if(id==185&&!compact){
                    auto mode_text=[&](int id){wchar_t b[128]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,128,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(b);};
                    invoke_id(25260);if(!until([&]{return mode_text(25260).find(L"выбрана")!=std::wstring::npos;}))throw std::runtime_error("Quick diagnostic preset did not select");invoke_id(25261);if(!until([&]{return mode_text(25261).find(L"выбрана")!=std::wstring::npos;}))throw std::runtime_error("Full diagnostic preset did not select");
                    auto target_field=child(hwnd,10);DWORD_PTR set=0;if(!target_field||!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(target.c_str()),SMTO_ABORTIFHUNG,1000,&set))throw std::runtime_error("Owned diagnostic fixture URL unavailable");
                    auto consent_hwnd=child(hwnd,14);if(!consent_hwnd)throw std::runtime_error("Diagnostic consent missing");if(SendMessageW(consent_hwnd,BM_GETCHECK,0,0)!=BST_CHECKED){Ptr<IUIAutomationElement> consent;check(automation->ElementFromHandle(consent_hwnd,consent.put()),"diagnostic consent element");Ptr<IUIAutomationTogglePattern> toggle;check(consent->GetCurrentPatternAs(UIA_TogglePatternId,__uuidof(IUIAutomationTogglePattern),reinterpret_cast<void**>(toggle.put())),"diagnostic consent toggle");check(toggle->Toggle(),"confirm owned reference fixture");}
                    std::size_t prior=0;{contour::Store fixture(data,true);prior=fixture.reports().size();}
                    invoke_name(L"Проверить ресурс");
                    if(!until([&]{try{contour::Store saved(data,true);auto reports=saved.reports();return reports.size()>prior&&std::any_of(reports.begin(),reports.end(),[&](const auto& report){return report.title=="Диагностика блокировок"&&report.target==contour::redact_url(url)&&report.state==contour::TaskState::completed&&report.result=="success"&&std::any_of(report.facts.begin(),report.facts.end(),[](const auto& f){return f.stage=="HTTP"&&f.detail.find("200")!=std::string::npos;})&&std::any_of(report.facts.begin(),report.facts.end(),[](const auto& f){return f.stage=="Trace"&&f.state=="reached";});});}catch(...){return false;}},55))throw std::runtime_error("Owned loopback reference diagnostic not completed");
                    // The actual Start action opens the detailed report; verify it, then return via its Back control.
                    if(!until([&]{return child(hwnd,407)!=nullptr;}))throw std::runtime_error("Owned diagnostic detailed report not opened");
                    invoke_id(407);if(!until([&]{return child(hwnd,400)!=nullptr;}))throw std::runtime_error("Owned diagnostic technical report not opened");
                    auto details=read_edit(400);if(details.find(L"HTTP [response]")==std::wstring::npos||details.find(L"Trace [reached]")==std::wstring::npos||details.find(L"200")==std::wstring::npos)throw std::runtime_error("Owned diagnostic technical report lacks verified HTTP/Trace facts");
                    snapshot(hwnd,evidence/L"design-expanded-diagnostics-owned-report.png");
                    if(!heading(L"Диагностика сети"))throw std::runtime_error("Owned technical report lost its Diagnostics section context");{auto view=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr),edit=child(hwnd,400);RECT outer{},body{};DWORD parent_pid=0,edit_pid=0;GetWindowThreadProcessId(hwnd,&parent_pid);if(edit)GetWindowThreadProcessId(edit,&edit_pid);if(!view||!edit||GetParent(edit)!=view||parent_pid!=edit_pid||!GetWindowRect(view,&outer)||!GetWindowRect(edit,&body)||body.left<outer.left||body.top<outer.top||body.right>outer.right||body.bottom>outer.bottom||body.bottom<=body.top)throw std::runtime_error("Expanded technical report native Edit clipped outside actual viewport");geometry_receipt<<"Owned technical report fully visible native Edit "<<body.right-body.left<<"x"<<body.bottom-body.top<<" within viewport "<<outer.right-outer.left<<"x"<<outer.bottom-outer.top<<" · real HTTP200/Trace UIA and Diagnostics heading\n";}
                    invoke_name(L"Назад");
                    auto diagnostic_control_text=[&](int id){wchar_t b[2048]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,2048,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(b);};
                    auto diagnostic_text=[&]{return diagnostic_control_text(5419);};
                    if(!until([&]{return child(hwnd,5419)&&diagnostic_text().find(L"HTTP 2xx")!=std::wstring::npos&&diagnostic_control_text(5427).find(L"200")!=std::wstring::npos&&diagnostic_control_text(5420).find(L"Имя разрешено")!=std::wstring::npos&&diagnostic_control_text(5422).find(L"TCP установлен")!=std::wstring::npos&&diagnostic_control_text(5424).find(L"Не требуется")!=std::wstring::npos&&diagnostic_control_text(5426).find(L"HTTP 2xx")!=std::wstring::npos&&diagnostic_control_text(5428).find(L"цель достигнута")!=std::wstring::npos&&diagnostic_control_text(5429).find(L"/2")!=std::wstring::npos;})){snapshot(hwnd,evidence/L"diagnostic-dashboard-failure.png");throw std::runtime_error("Completed owned diagnostic HTTP/Trace facts not visible after Back");}
                    if(read_edit(10)!=target)throw std::runtime_error("Returning from owned diagnostic report lost original target");
                    {contour::Store saved(data,true);const auto reports=saved.reports();auto measured=std::find_if(reports.begin(),reports.end(),[&](const auto& r){return r.title=="Диагностика блокировок"&&r.target==contour::redact_url(url)&&r.result=="success";});if(measured==reports.end())throw std::runtime_error("Actual diagnostic timing report missing");const auto timings=contour::diagnostic_timings(*measured);for(int n:{0,1,3}){const auto expected=std::to_wstring(timings[n].elapsed_ms)+L" мс";if(!timings[n].samples||diagnostic_control_text(25270+n)!=expected)throw std::runtime_error("Actual measured diagnostic stage duration not bound to chart");}if(diagnostic_control_text(25272)!=L"—"||diagnostic_control_text(25274)!=L"—")throw std::runtime_error("Plain HTTP diagnostic invented TLS or mixed error time");}
                    DWORD_PTR diag_scroll=0;SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_BOTTOM,0),0,SMTO_ABORTIFHUNG,1000,&diag_scroll);if(!until([&]{auto last=child(hwnd,25274);if(!last)return false;RECT v{},c{};GetWindowRect(GetParent(last),&v);GetWindowRect(last,&c);return c.top>=v.top&&c.bottom<=v.bottom;}))throw std::runtime_error("Actual diagnostic timing chart not reachable by scrolling");snapshot(hwnd,evidence/L"design-diagnostic-owned-timing-chart.png");SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&diag_scroll);
                    snapshot(hwnd,evidence/L"design-expanded-diagnostics-owned-loopback.png");
                    auto edited=target+L"?other-owned-path";target_field=child(hwnd,10);if(!target_field||!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(edited.c_str()),SMTO_ABORTIFHUNG,1000,&set)||!until([&]{return diagnostic_text().starts_with(L"Выполните проверку")&&diagnostic_control_text(25269)==L"Нет измерений"&&diagnostic_control_text(25270)==L"—"&&diagnostic_control_text(25271)==L"—"&&diagnostic_control_text(25273)==L"—";}))throw std::runtime_error("Edited private URL kept stale diagnostic result");
                    invoke_id(25260);if(!until([&]{return mode_text(25260).find(L"выбрана")!=std::wstring::npos;}))throw std::runtime_error("Quick owned cancellation fixture mode unavailable");
                    LoopbackFixture slow_report;const auto slow_url=slow_report.url("/slow");const auto slow_input=contour::wide(slow_url);target_field=child(hwnd,10);
                    if(!target_field||!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(slow_input.c_str()),SMTO_ABORTIFHUNG,1000,&set))throw std::runtime_error("Owned cancellation target unavailable");
                    consent_hwnd=child(hwnd,14);if(SendMessageW(consent_hwnd,BM_GETCHECK,0,0)!=BST_CHECKED){Ptr<IUIAutomationElement> consent;check(automation->ElementFromHandle(consent_hwnd,consent.put()),"owned cancellation consent element");Ptr<IUIAutomationTogglePattern> toggle;check(consent->GetCurrentPatternAs(UIA_TogglePatternId,__uuidof(IUIAutomationTogglePattern),reinterpret_cast<void**>(toggle.put())),"owned cancellation consent toggle");check(toggle->Toggle(),"confirm owned cancellation target");}
                    invoke_name(L"Проверить ресурс");if(!until([&]{return child(hwnd,407)!=nullptr;}))throw std::runtime_error("Owned in-flight report unavailable");invoke_name(L"Назад");
                    if(!until([&]{auto stop=child(hwnd,25263);return stop&&IsWindowEnabled(stop)&&child(hwnd,10);},3))throw std::runtime_error("Active diagnostic stop unavailable after Back");
                    const auto edited_while_running=slow_input+L"?different-draft";target_field=child(hwnd,10);if(!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(edited_while_running.c_str()),SMTO_ABORTIFHUNG,1000,&set))throw std::runtime_error("Edited in-flight diagnostic draft unavailable");
                    if(!child(hwnd,25263)||!IsWindowEnabled(child(hwnd,25263)))throw std::runtime_error("Editing current draft disabled exact active report stop");invoke_id(25263);
                    if(!until([&]{try{contour::Store saved(data,true);const auto reports=saved.reports();return std::any_of(reports.begin(),reports.end(),[&](const auto& r){return r.title=="Диагностика блокировок"&&r.target==contour::redact_url(slow_url)&&r.state==contour::TaskState::cancelled;});}catch(...){return false;}},15))throw std::runtime_error("Exact in-flight report was not cancelled after draft changed");
                    std::ofstream(evidence/L"diagnostic-active-cancel.txt")<<"Actual owned report remained cancellable after editing a different draft; persisted original report cancelled, no new draft executed.\n";
                }
                if(id==187&&!compact){
                    const auto owned_browser_target=target+L"?fixture_bookmark_token=never_save#owned-fragment";
                    auto target_field=child(hwnd,10);DWORD_PTR set=0;if(!target_field||!SendMessageTimeoutW(target_field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(owned_browser_target.c_str()),SMTO_ABORTIFHUNG,1000,&set))throw std::runtime_error("Owned browser fixture URL unavailable");
                    invoke_name(L"Перейти");if(!until([&]{return child(hwnd,278)&&child(hwnd,279);}))throw std::runtime_error("Actual browser view did not open");
                    std::wstring status;auto browser_done=[&]{wchar_t b[1024]{};DWORD_PTR got=0;auto c=child(hwnd,278);if(c&&SendMessageTimeoutW(c,WM_GETTEXT,1024,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&got))status=b;return status.find(L"HTTP ")!=std::wstring::npos||status.find(L"Страница загружена")!=std::wstring::npos||status.find(L"отсутствует")!=std::wstring::npos||status.find(L"не подключён")!=std::wstring::npos||status.find(L"Ошибка")!=std::wstring::npos||status.find(L"Не удалось")!=std::wstring::npos||status.find(L"не завершился")!=std::wstring::npos||status.find(L"слишком стар")!=std::wstring::npos||status.find(L"недоступен")!=std::wstring::npos;};
                    if(!until(browser_done,70))throw std::runtime_error("WebView2 did not reach an explicit terminal state");
                    {contour::Store saved(data,true);if(!saved.get("browser-site-ledger-dpapi-v1").empty())throw std::runtime_error("Ordinary browser auto-wrote history with opt-in disabled");}
                    if(status.find(L"HTTP 200")!=std::wstring::npos){
                        if(!until([&]{auto ctl=child(hwnd,25253);return ctl&&IsWindowEnabled(ctl);}))throw std::runtime_error("Loaded ordinary site cannot be favorited");
                        invoke_id(25253);if(!until([&]{try{contour::Store saved(data,true);const auto ledger=contour::read_browser_ledger(saved);return !ledger.history_enabled&&ledger.history.empty()&&ledger.favorites.size()==1&&ledger.favorites.front().origin==contour::Url::parse(contour::utf8(target)).origin();}catch(...){return false;}}))throw std::runtime_error("Explicit owned browser favorite was not persisted without history");
                        const auto before_optin=child(hwnd,25250);invoke_id(25250);HWND consent=nullptr;
                        if(!until([&]{struct C{DWORD pid;HWND found;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,IDYES)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));consent=c.found;return consent!=nullptr;}))throw std::runtime_error("History explicit opt-in confirmation absent");
                        PostMessageW(consent,WM_COMMAND,MAKEWPARAM(IDYES,BN_CLICKED),0);
                        if(!until([&]{try{contour::Store saved(data,true);const auto ledger=contour::read_browser_ledger(saved);auto fresh=child(hwnd,25250);return fresh&&fresh!=before_optin&&ledger.history_enabled&&ledger.history.empty();}catch(...){return false;}}))throw std::runtime_error("History opt-in retroactively stored previous visit");
                        LoopbackFixture later_browser;const auto later_origin=contour::Url::parse(later_browser.url("/200")).origin();const auto later_target=contour::wide(later_browser.url("/200"));auto address=child(hwnd,10);DWORD_PTR edited=0;if(!address||!SendMessageTimeoutW(address,WM_SETTEXT,0,reinterpret_cast<LPARAM>(later_target.c_str()),SMTO_ABORTIFHUNG,1000,&edited))throw std::runtime_error("Next owned browser URL input unavailable");
                        // A real user leaves the URL field before pressing Go. Wait through
                        // two 500 ms refresh timers while the previous page remains loaded.
                        auto focus_target=child(hwnd,25250);Ptr<IUIAutomationElement> focus_control;check(automation->ElementFromHandle(focus_target,focus_control.put()),"Browser draft focus target");check(focus_control->SetFocus(),"Leave browser address draft without submitting");
                        std::this_thread::sleep_for(std::chrono::milliseconds(1250));if(read_edit(10)!=later_target||later_browser.requests.load()!=0)throw std::runtime_error("Unsubmitted browser address overwritten by refresh or reached owned server");
                        // The page bookmark action must use the actual completed document, never this unsubmitted draft.
                        const auto old_bookmark=contour::browser_page_bookmark_candidate(contour::BrowserMode::web,contour::utf8(owned_browser_target));const auto later_bookmark=contour::browser_page_bookmark_candidate(contour::BrowserMode::web,contour::utf8(later_target));
                        if(!old_bookmark||!old_bookmark->removed_query_fragment||!later_bookmark)throw std::runtime_error("Owned bookmark fixture candidate missing");
                        auto answer_page_bookmark=[&](const wchar_t* title,const std::wstring& expected,const std::wstring& forbidden,int answer,bool stripped=false){
                            HWND dialog=nullptr;if(!until([&]{struct C{DWORD pid;const wchar_t* title;HWND found;int answer;};C c{process.dwProcessId,title,nullptr,answer};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{},name[128]{};GetClassNameW(w,cls,64);GetWindowTextW(w,name,128);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&std::wstring(name)==c->title&&GetDlgItem(w,c->answer)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.found;return dialog!=nullptr;}))throw std::runtime_error("Page bookmark explicit preview dialog absent");
                            struct Preview{std::wstring actual;};Preview preview;EnumChildWindows(dialog,[](HWND w,LPARAM p){auto* v=reinterpret_cast<Preview*>(p);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(std::wstring(cls)==L"Static"){wchar_t text[4096]{};DWORD_PTR got=0;if(SendMessageTimeoutW(w,WM_GETTEXT,4096,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got))v->actual+=text;}return TRUE;},reinterpret_cast<LPARAM>(&preview));
                            if(preview.actual.find(expected)==std::wstring::npos||(!forbidden.empty()&&preview.actual.find(forbidden)!=std::wstring::npos)||(stripped&&(preview.actual.find(L"Параметры запроса и фрагмент исключены")==std::wstring::npos||preview.actual.find(L"never_save")!=std::wstring::npos||preview.actual.find(L"owned-fragment")!=std::wstring::npos)))throw std::runtime_error("Page bookmark preview not actual selected URL or stripped parts not explicit");
                            PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(answer,BN_CLICKED),0);if(!until([&]{return !IsWindow(dialog);}))throw std::runtime_error("Page bookmark dialog did not dismiss");
                        };
                        std::string history_before_bookmark;{contour::Store saved(data,true);history_before_bookmark=saved.get("browser-site-ledger-dpapi-v1");if(!contour::read_browser_page_bookmarks(saved).empty())throw std::runtime_error("Page bookmark auto-populated");}
                        if(!until([&]{auto c=child(hwnd,25571);return c&&IsWindowEnabled(c);}))throw std::runtime_error("Actual page bookmark action disabled");
                        invoke_id(25571);answer_page_bookmark(L"Закладка страницы",contour::wide(old_bookmark->url),later_target,IDNO,true);
                        {contour::Store saved(data,true);if(!saved.get("browser-page-bookmarks-dpapi-v1").empty())throw std::runtime_error("Declined page bookmark persisted");}
                        invoke_id(25571);answer_page_bookmark(L"Закладка страницы",contour::wide(old_bookmark->url),later_target,IDYES,true);
                        if(!until([&]{try{contour::Store saved(data,true);const auto pages=contour::read_browser_page_bookmarks(saved);return pages.size()==1&&pages[0].url==old_bookmark->url&&saved.get("browser-site-ledger-dpapi-v1")==history_before_bookmark;}catch(...){return false;}})||later_browser.requests.load()!=0||read_edit(10)!=later_target)throw std::runtime_error("Page bookmark stored draft, changed origin ledger, or submitted draft");

                        RECT old_window{};GetWindowRect(hwnd,&old_window);const auto old_width=old_window.right-old_window.left,old_height=old_window.bottom-old_window.top;auto old_address=child(hwnd,10);SetWindowPos(hwnd,HWND_TOP,old_window.left,old_window.top,old_width-2,old_height,SWP_SHOWWINDOW);
                        if(!until([&]{try{return child(hwnd,10)&&child(hwnd,10)!=old_address&&read_edit(10)==later_target;}catch(...){return false;}}))throw std::runtime_error("Browser address draft lost on actual native layout rebuild");
                        SetWindowPos(hwnd,HWND_TOP,old_window.left,old_window.top,old_width,old_height,SWP_SHOWWINDOW);if(!until([&]{try{RECT current{};return GetWindowRect(hwnd,&current)&&current.right-current.left==old_width&&child(hwnd,10)&&read_edit(10)==later_target;}catch(...){return false;}})||later_browser.requests.load()!=0)throw std::runtime_error("Browser address draft lost on restore or navigated without Go");
                        invoke_name(L"Перейти");if(!until([&]{try{contour::Store saved(data,true);const auto ledger=contour::read_browser_ledger(saved);return later_browser.requests.load()>0&&browser_done()&&status.find(L"HTTP 200")!=std::wstring::npos&&ledger.history_enabled&&ledger.history.size()==1&&ledger.history.front().origin==later_origin&&ledger.favorites.size()==1;}catch(...){return false;}},25)){
                            std::string observed="<unavailable>";std::size_t count=0,favorites=0;bool enabled=false;try{contour::Store saved(data,true);const auto ledger=contour::read_browser_ledger(saved);count=ledger.history.size();favorites=ledger.favorites.size();enabled=ledger.history_enabled;if(count)observed=ledger.history.front().origin;}catch(...){}browser_done();std::cerr<<"Owned browser request count="<<later_browser.requests.load()<<" expected origin="<<later_origin<<" actual origin="<<observed<<" ledger entries="<<count<<" favorites="<<favorites<<" opt-in="<<enabled<<" terminal="<<contour::utf8(status)<<" input="<<contour::utf8(read_edit(10))<<"\n";throw std::runtime_error("New owned web visit did not persist after opt-in");}
                        std::ofstream(evidence/L"browser-address-draft.txt")<<"Exact unsubmitted owned address survived focus loss, two refresh timers, native resize and restore; no request before explicit Go. Then actual second origin HTTP 200 and exact opt-in history record.\n";
                        if(!until([&]{auto c=child(hwnd,25571);return c&&IsWindowEnabled(c);}))throw std::runtime_error("Second actual page bookmark action disabled");invoke_id(25571);answer_page_bookmark(L"Закладка страницы",contour::wide(later_bookmark->url),contour::wide(old_bookmark->url),IDYES);
                        if(!until([&]{try{contour::Store saved(data,true);auto rows=contour::read_browser_page_bookmarks(saved);return rows.size()==2&&rows[0].url==later_bookmark->url&&rows[1].url==old_bookmark->url;}catch(...){return false;}}))throw std::runtime_error("Distinct second actual page bookmark not persisted");

                        const auto before_optout=child(hwnd,25250);invoke_id(25250);if(!until([&]{try{contour::Store saved(data,true);const auto ledger=contour::read_browser_ledger(saved);auto fresh=child(hwnd,25250);return fresh&&fresh!=before_optout&&!ledger.history_enabled&&ledger.history.size()==1&&ledger.history.front().origin==later_origin;}catch(...){return false;}}))throw std::runtime_error("History opt-out not persisted, or removed unrelated history");
                        std::ofstream(evidence/L"browser-history-ordinary.txt")<<"Actual owned WebView2: explicit favorite with history off; opt-in did not backfill previous page; a distinct subsequent owned origin recorded; disabling retained existing record. No public request or private-mode ledger.\n";
                        invoke_id(25570);if(!until([&]{return child(hwnd,25573)&&child(hwnd,25574)&&child(hwnd,25575)&&heading(L"Браузер и приватные сети");}))throw std::runtime_error("Actual page bookmark manager missing");snapshot(hwnd,evidence/L"browser-page-bookmarks-owned.png");
                        invoke_id(25575);answer_page_bookmark(L"Удаление закладки",contour::wide(later_bookmark->url),contour::wide(old_bookmark->url),IDYES);
                        if(!until([&]{try{contour::Store saved(data,true);auto rows=contour::read_browser_page_bookmarks(saved);return rows.size()==1&&rows[0].url==old_bookmark->url&&child(hwnd,25574);}catch(...){return false;}}))throw std::runtime_error("Actual page bookmark deletion not applied");
                        auto first_open=[&]{auto c=child(hwnd,25574);wchar_t name[2048]{};DWORD_PTR got=0;return c&&SendMessageTimeoutW(c,WM_GETTEXT,2048,reinterpret_cast<LPARAM>(name),SMTO_ABORTIFHUNG,500,&got)&&std::wstring(name)==L"Открыть закладку "+contour::wide(old_bookmark->url);};
                        if(!until(first_open))throw std::runtime_error("Remaining exact page bookmark open control missing");invoke_id(25574);
                        if(!until([&]{try{auto c=child(hwnd,25571);return c&&IsWindowEnabled(c)&&!child(hwnd,25573)&&browser_done()&&status.find(L"HTTP 200")!=std::wstring::npos&&read_edit(10)==contour::wide(old_bookmark->url);}catch(...){return false;}},65))throw std::runtime_error("Explicit page bookmark did not open exact actual page");
                        {contour::Store saved(data,true);const auto site=contour::read_browser_ledger(saved);if(site.history_enabled||site.history.size()!=1||site.history.front().origin!=later_origin||site.favorites.size()!=1)throw std::runtime_error("Page bookmark open/remove altered disabled origin ledger");}
                        snapshot(hwnd,evidence/L"design-expanded-browser-owned-loopback.png");
                        std::ofstream(evidence/L"browser-page-bookmarks-ordinary.txt")<<"Actual owned WebView2 explicit page preview denied then accepted on previous loaded page while address draft was unsubmitted; distinct second actual page, exact DPAPI reopen, explicit remove and open, origin ledger independent.\n";
                        std::string saved_sites,saved_pages;{contour::Store saved(data,true);saved_sites=saved.get("browser-site-ledger-dpapi-v1");saved_pages=saved.get("browser-page-bookmarks-dpapi-v1");}
                        if(!until([&]{auto c=child(hwnd,25577);return c&&IsWindowEnabled(c);}))throw std::runtime_error("Actual ordinary WebView2 data action missing");
                        const auto requests_before_clear=later_browser.requests.load();auto clear_draft=child(hwnd,10);DWORD_PTR draft_written=0;
                        if(!clear_draft||!SendMessageTimeoutW(clear_draft,WM_SETTEXT,0,reinterpret_cast<LPARAM>(later_target.c_str()),SMTO_ABORTIFHUNG,1000,&draft_written)||read_edit(10)!=later_target)throw std::runtime_error("Owned clear-stage address draft not written");
                        invoke_id(25577);answer_page_bookmark(L"Данные встроенного браузера",L"Вы можете выйти из аккаунтов",L"",IDNO);
                        if(!until([&]{return child(hwnd,25571)&&IsWindowEnabled(child(hwnd,25571))&&browser_done()&&status.find(L"HTTP 200")!=std::wstring::npos;} )||read_edit(10)!=later_target||later_browser.requests.load()!=requests_before_clear)throw std::runtime_error("Declined data clear changed actual page or draft");
                        invoke_id(25576);answer_page_bookmark(L"Данные встроенного браузера",L"дисковый кэш",L"",IDYES);
                        auto clear_text=[&](int id){auto ctl=child(hwnd,id);wchar_t value[2048]{};DWORD_PTR got=0;if(ctl&&SendMessageTimeoutW(ctl,WM_GETTEXT,2048,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,500,&got))return std::wstring(value);return std::wstring{};};
                        if(!until([&]{return clear_text(278).find(L"WebView2 подтвердил очистку выбранных данных")!=std::wstring::npos&&clear_text(25583).find(L"Дисковый кэш · подтверждено · WebView2 подтвердил")!=std::wstring::npos;},40))throw std::runtime_error("Actual GUI WebView2 cache callback missing: "+contour::utf8(clear_text(278))+" / "+contour::utf8(clear_text(25583)));
                        if(read_edit(10)!=later_target||later_browser.requests.load()!=requests_before_clear)throw std::runtime_error("Accepted cache clear reset or sent unsubmitted draft");
                        auto enabled=[&](int id){auto c=child(hwnd,id);return c&&IsWindowEnabled(c);};
                        if(!until([&]{return enabled(25582)&&enabled(25581);}))throw std::runtime_error("Browser Go/Reload not restored after actual callback");
                        invoke_id(25582);
                        if(!until([&]{return later_browser.requests.load()>requests_before_clear&&browser_done()&&status.find(L"HTTP 200")!=std::wstring::npos&&enabled(25579)&&enabled(25578);},25))throw std::runtime_error("Actual explicit Go after cache clear did not restore previous navigation path");
                        invoke_id(25578);answer_page_bookmark(L"Данные встроенного браузера",L"историю профиля WebView2",L"",IDYES);
                        if(!until([&]{return clear_text(278).find(L"WebView2 подтвердил очистку выбранных данных")!=std::wstring::npos&&clear_text(25583).find(L"История WebView2 · подтверждено · WebView2 подтвердил")!=std::wstring::npos&&enabled(25578)&&enabled(25582)&&!enabled(25579)&&!enabled(25580)&&!enabled(25571)&&read_edit(10).empty();},40)){
                            snapshot(hwnd,evidence/L"browser-webview-history-clear-failed.png");throw std::runtime_error("Actual history callback or disabled Back/Forward state absent: top="+contour::utf8(clear_text(278))+" receipt="+contour::utf8(clear_text(25583))+" edit="+contour::utf8(read_edit(10))+" history="+std::to_string(enabled(25578))+" go="+std::to_string(enabled(25582))+" back="+std::to_string(enabled(25579))+" forward="+std::to_string(enabled(25580))+" bookmark="+std::to_string(enabled(25571)));
                        }
                        {contour::Store saved(data,true);if(saved.get("browser-site-ledger-dpapi-v1")!=saved_sites||saved.get("browser-page-bookmarks-dpapi-v1")!=saved_pages)throw std::runtime_error("Actual WebView2 clear modified Contour protected ledger");}
                        snapshot(hwnd,evidence/L"browser-webview-data-cleared.png");std::ofstream(evidence/L"browser-webview-data-cleared.txt")<<"Actual ordinary UI site-data logout warning declined; existing page retained. Explicit disk cache accepted -> real callback success, unsubmitted draft preserved/no request; explicit Go restored actual Back, history clear callback disabled Back/Forward. Independent history and bookmarks unchanged.\n";


                    }
                    // WebView2 is optional. Capture real page or actual runtime/error receipt, never inject an image.
                    if(!std::filesystem::exists(evidence/L"design-expanded-browser-owned-loopback.png"))snapshot(hwnd,evidence/L"design-expanded-browser-owned-loopback.png");
                    invoke_name(L"Сети");if(!until([&]{return child(hwnd,5393)!=nullptr;}))throw std::runtime_error("Browser did not return to home screen");
                }
                if(id==183&&!compact){
                    if(!until([&]{return child(hwnd,5410)&&child(hwnd,5113)&&child(hwnd,5114)&&child(hwnd,5412);}))throw std::runtime_error("Reference DNS catalog controls missing");
                    snapshot(hwnd,evidence/L"design-expanded-dns-catalog.png");
                    SCROLLINFO scroll_info{sizeof(SCROLLINFO),SIF_ALL};if(!GetScrollInfo(hwnd,SB_VERT,&scroll_info)||scroll_info.nMax<=static_cast<int>(scroll_info.nPage))throw std::runtime_error("Native catalog scroll range absent");
                    DWORD_PTR scroll_result=0;if(!SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_BOTTOM,0),0,SMTO_ABORTIFHUNG,1000,&scroll_result))throw std::runtime_error("Native catalog scroll bottom unresponsive");
                    if(!until([&]{SCROLLINFO si{sizeof(SCROLLINFO),SIF_POS};return GetScrollInfo(hwnd,SB_VERT,&si)&&si.nPos>0;}))throw std::runtime_error("Native catalog bottom scroll did not move");
                    if(!SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&scroll_result)||!until([&]{SCROLLINFO si{sizeof(SCROLLINFO),SIF_POS};return GetScrollInfo(hwnd,SB_VERT,&si)&&si.nPos==0;}))throw std::runtime_error("Native catalog top scroll did not restore");
                    if(!SendMessageTimeoutW(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),0,SMTO_ABORTIFHUNG,1000,&scroll_result)||!until([&]{SCROLLINFO si{sizeof(SCROLLINFO),SIF_POS};return GetScrollInfo(hwnd,SB_VERT,&si)&&si.nPos>0;}))throw std::runtime_error("Native catalog wheel scroll did not move");
                    SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&scroll_result);
                    auto read_text=[&](int key){auto ctl=child(hwnd,key);wchar_t b[512]{};DWORD_PTR count=0;if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(b),SMTO_ABORTIFHUNG,1000,&count);return std::wstring(b);};
                    auto set_query=[&](const wchar_t* query){auto field=child(hwnd,10);DWORD_PTR result=0;if(!field||!SendMessageTimeoutW(field,WM_SETTEXT,0,reinterpret_cast<LPARAM>(query),SMTO_ABORTIFHUNG,1000,&result))throw std::runtime_error("Catalog query edit unavailable");invoke_name(L"Поиск DNS");};
                    if(!IsWindowEnabled(child(hwnd,5413)))throw std::runtime_error("Catalog fixture unexpectedly fits only one page");
                    invoke_id(5413);if(!until([&]{return read_text(5412).starts_with(L"2 /");}))throw std::runtime_error("Catalog next-page action failed");
                    set_query(L"contour-nonexistent-fixture-provider");if(!until([&]{return child(hwnd,5411)&&!child(hwnd,5412);}))throw std::runtime_error("Catalog no-results filter failed");
                    set_query(L"");if(!until([&]{return read_text(5412).starts_with(L"1 /");}))throw std::runtime_error("Catalog filter reset failed");
                    invoke_id(5114);if(!until([&]{return read_text(5114)==L"✓ Выбран DoH"&&child(hwnd,5414)&&IsWindowEnabled(child(hwnd,5414));}))throw std::runtime_error("Catalog selection did not settle");
                    std::string previous_runtime,selected_provider;{contour::Store fixture(data,true);previous_runtime=fixture.get("runtime-intent-v1");selected_provider=fixture.get("smart-dns-selected-v1");}
                    invoke_id(5414);if(!until([&]{return child(hwnd,5415)!=nullptr;}))throw std::runtime_error("Assignment picker unavailable");
                    invoke_name(L"Claude");HWND confirmation=nullptr;
                    if(!until([&]{struct C{DWORD pid;HWND found;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,IDYES)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));confirmation=c.found;return confirmation!=nullptr;}))throw std::runtime_error("Assignment confirmation absent");
                    PostMessageW(confirmation,WM_COMMAND,MAKEWPARAM(IDYES,BN_CLICKED),0);
                    if(!until([&]{return child(hwnd,5410)&&!child(hwnd,5415);}))throw std::runtime_error("Assignment did not return to catalog");
                    {contour::Store fixture(data,true);auto cards=contour::routing_cards(fixture);auto card=std::find_if(cards.begin(),cards.end(),[](const auto& c){return c.name=="Claude";});if(card==cards.end()||card->provider_id!=selected_provider||fixture.get("runtime-intent-v1")!=previous_runtime)throw std::runtime_error("Assignment not persisted or runtime intent changed");}
                    invoke_id(5322);if(!until([&]{return child(hwnd,5320)&&!child(hwnd,5410);}))throw std::runtime_error("Reference DNS catalog cannot return to comparison");
                    // No live internet requests: editing the desired scope must not create a measured state or start a probe.
                    auto scope_note=[&]{wchar_t value[512]{};DWORD_PTR got=0;auto ctl=child(hwnd,25449);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(value);};
                    if(!until([&]{return scope_note().find(L"измерений нет")!=std::wstring::npos;}))throw std::runtime_error("Unmeasured comparison is not labelled honestly");
                    auto custom=child(hwnd,13);DWORD_PTR changed=0;if(!custom||!SendMessageTimeoutW(custom,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"fixture.example.com"),SMTO_ABORTIFHUNG,1000,&changed)||!changed)throw std::runtime_error("DNS scope edit failed");
                    if(!until([&]{return scope_note().find(L"измерений нет")!=std::wstring::npos&&child(hwnd,5320)&&IsWindowEnabled(child(hwnd,5320));}))throw std::runtime_error("DNS scope edit invented a measurement or started probe");
                    custom=child(hwnd,13);changed=0;if(!custom||!SendMessageTimeoutW(custom,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""),SMTO_ABORTIFHUNG,1000,&changed)||!changed)throw std::runtime_error("DNS scope cleanup failed");
                    std::ofstream(evidence/L"dns-scope-unmeasured.txt")<<"PASS actual comparison editable scope with no current evidence; no probe launched; native owned matrix verifies stale receipt separately\n";

                }
            }
        }
        // Exercise real app zoom controls at the requested ASUS-size window; CI screen may clamp the physical rectangle.
        SetWindowPos(hwnd,HWND_TOP,10,10,1336,768,SWP_SHOWWINDOW);invoke_id(190);
        if(!until([&]{return child(hwnd,5418)!=nullptr;}))throw std::runtime_error("Tray-close preference control absent");
        {StartupRegistryFixture startup_fixture;if(startup_fixture.allowed){auto control=child(hwnd,5361);if(!control)throw std::runtime_error("Windows startup control absent");auto exe=std::filesystem::absolute(argv[1]).lexically_normal().make_preferred().wstring(),dir=data.lexically_normal().make_preferred().wstring();auto expected=contour::startup_command(exe,dir);(void)expected;auto matches=[&](const std::wstring& command){int count=0;auto args=CommandLineToArgvW(command.c_str(),&count);if(!args)return false;bool ok=false;if(count==4&&std::wstring(args[1])==L"--tray"&&std::wstring(args[2])==L"--data-dir"){auto actual_exe=std::filesystem::path(args[0]).lexically_normal().make_preferred().wstring(),actual_dir=std::filesystem::path(args[3]).lexically_normal().make_preferred().wstring();ok=CompareStringOrdinal(actual_exe.c_str(),-1,exe.c_str(),-1,TRUE)==CSTR_EQUAL&&CompareStringOrdinal(actual_dir.c_str(),-1,dir.c_str(),-1,TRUE)==CSTR_EQUAL;}LocalFree(args);return ok;};invoke_id(5361);if(!until([&]{auto current=StartupRegistryFixture::read();auto fresh=child(hwnd,5361);return current&&fresh&&fresh!=control&&matches(*current);}))throw std::runtime_error("Actual Windows Run value did not contain hidden tray command");control=child(hwnd,5361);invoke_id(5361);if(!until([&]{auto fresh=child(hwnd,5361);return !StartupRegistryFixture::read()&&fresh&&fresh!=control;}))throw std::runtime_error("Actual Windows Run value did not restore absence");std::ofstream(evidence/L"startup-registration.txt")<<"Disposable CI only: actual HKCU Run command persisted with --tray and exact data directory, then removed; no host user registration retained.\n";}}

        std::string close_before,runtime_before;{contour::Store saved(data,true);close_before=saved.get("close-to-tray-v1","1");runtime_before=saved.get("runtime-intent-v1");}
        auto preference_control=child(hwnd,5418);invoke_id(5418);
        if(!until([&]{try{contour::Store saved(data,true);auto fresh=child(hwnd,5418);return fresh&&fresh!=preference_control&&saved.get("close-to-tray-v1","1")!=close_before&&saved.get("runtime-intent-v1")==runtime_before;}catch(...){return false;}}))throw std::runtime_error("Tray-close UI preference did not save independently and redraw");
        preference_control=child(hwnd,5418);invoke_id(5418);
        if(!until([&]{try{contour::Store saved(data,true);auto fresh=child(hwnd,5418);return fresh&&fresh!=preference_control&&saved.get("close-to-tray-v1","1")==close_before&&saved.get("runtime-intent-v1")==runtime_before;}catch(...){return false;}}))throw std::runtime_error("Tray-close preference did not restore and redraw");
        for(int id:{5363,5364,5365,5366}){
            // Invoke is asynchronous and action tags change when the page rebuilds.
            // Do not re-navigate to the already displayed page and use an old HWND.
            if(!child(hwnd,id))invoke_id(190);
            if(!until([&]{return heading(L"Настройки")&&child(hwnd,id)!=nullptr;}))throw std::runtime_error("Visual scale control absent");
            auto old_scale_control=child(hwnd,id);invoke_id(id);const std::array<double,4> expected={.80,.90,1.00,1.15};const auto zoom=expected[id-5363];
            if(!until([&]{try{contour::Store saved(data,true);auto fresh=child(hwnd,id);return fresh&&fresh!=old_scale_control&&std::abs(std::stod(saved.get("zoom"))-zoom)<.001;}catch(...){return false;}})){snapshot(hwnd,evidence/L"scale-persistence-failure.png");throw std::runtime_error("Visual scale not persisted and redrawn: "+std::to_string(zoom));}
            RECT actual{},area{};GetWindowRect(hwnd,&actual);auto viewport=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);if(!viewport)throw std::runtime_error("Scale viewport absent");GetClientRect(viewport,&area);
            auto dc=GetDC(hwnd);const int dpi=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(hwnd,dc);geometry_receipt<<"ASUS requested 1336x768; actual "<<actual.right-actual.left<<"x"<<actual.bottom-actual.top<<" system DPI "<<dpi<<" app scale "<<zoom<<" viewport "<<area.right<<"x"<<area.bottom<<"\n";
            for(HWND control=GetWindow(viewport,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){if(!IsWindowVisible(control))continue;RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1))throw std::runtime_error("Horizontal overflow at app zoom "+std::to_string(zoom));}
            snapshot(hwnd,evidence/(L"design-1336-scale-"+std::to_wstring(static_cast<int>(zoom*100+.5))+L".png"));
            for(int nav:{182,183}){invoke_id(nav);if(!until([&]{return nav==182?heading(L"Маршрутизация")&&child(hwnd,5360):heading(L"Smart DNS")&&child(hwnd,5323);}))throw std::runtime_error("Scaled reference navigation failed");viewport=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);if(!viewport)throw std::runtime_error("Scaled reference viewport absent");GetClientRect(viewport,&area);const auto logical=area.right*96.0/dpi/zoom;geometry_receipt<<"Scaled page "<<nav<<" logical viewport "<<logical<<"\n";{contour::Store saved(data,true);if(std::abs(std::stod(saved.get("zoom"))-zoom)>=.001)throw std::runtime_error("Zoom persistence changed after navigation");}if(nav==183&&logical>=730&&!child(hwnd,5410))throw std::runtime_error("Wide catalog unexpectedly used compact layout");for(HWND control=GetWindow(viewport,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){if(!IsWindowVisible(control))continue;RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1))throw std::runtime_error("Scaled reference horizontal overflow");}check_row_centers(hwnd,nav,"scale shell "+std::to_string(zoom),2);check_row_centers(viewport,nav,"scale "+std::to_string(zoom),child(hwnd,5410)&&!child(hwnd,25720)?2:0);if(nav==182)verify_native_routes(viewport,"scale "+std::to_string(zoom));if(nav==183&&child(hwnd,5410)){auto icons=actual_provider_marks(viewport,true);if(icons.empty())throw std::runtime_error("No real provider marks at selected scale");for(std::size_t i=0;i<icons.size();++i)verify_provider_mark(icons[i].first,i);}snapshot(hwnd,evidence/(L"design-1336-scale-"+std::to_wstring(static_cast<int>(zoom*100+.5))+L"-page-"+std::to_wstring(nav)+L".png"));}
        }
        // Actual supported ASUS-like desktop mode, maximized through native caption control at the user's 90% preference.
        invoke_id(190);if(!until([&]{return heading(L"Настройки")&&child(hwnd,5364);}))throw std::runtime_error("Maximized ASUS scale control absent");auto scale_before_max=child(hwnd,5364);invoke_id(5364);if(!until([&]{try{contour::Store saved(data,true);return child(hwnd,5364)&&child(hwnd,5364)!=scale_before_max&&std::abs(std::stod(saved.get("zoom"))-.90)<.001;}catch(...){return false;}}))throw std::runtime_error("ASUS 90% scale not persisted");
        const bool asus_mode=reference_display.asus(geometry_receipt);if(!until([&]{return child(hwnd,100)&&child(hwnd,227);}))throw std::runtime_error("Native shell controls missing after display mode change");auto stable_asus_nav=child(hwnd,100);auto stable_asus_footer=child(hwnd,227);PostMessageW(hwnd,WM_SYSCOMMAND,SC_MAXIMIZE,0);if(!until([&]{return IsZoomed(hwnd)&&child(hwnd,100)==stable_asus_nav&&child(hwnd,227)==stable_asus_footer;}))throw std::runtime_error("ASUS window did not maximize with stable shell");
        MONITORINFO actual_monitor{sizeof(actual_monitor)};if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&actual_monitor))throw std::runtime_error("Actual maximized work area unavailable");RECT client_screen{};GetClientRect(hwnd,&client_screen);MapWindowPoints(hwnd,nullptr,reinterpret_cast<POINT*>(&client_screen),2);auto work=actual_monitor.rcWork;
        geometry_receipt<<"MAXIMIZED 90% actual monitor "<<actual_monitor.rcMonitor.right-actual_monitor.rcMonitor.left<<"x"<<actual_monitor.rcMonitor.bottom-actual_monitor.rcMonitor.top<<"; work area "<<work.right-work.left<<"x"<<work.bottom-work.top<<"; client "<<client_screen.right-client_screen.left<<"x"<<client_screen.bottom-client_screen.top<<"; taskbar/reserved area "<<(work.bottom-work.top!=actual_monitor.rcMonitor.bottom-actual_monitor.rcMonitor.top||work.right-work.left!=actual_monitor.rcMonitor.right-actual_monitor.rcMonitor.left?"yes":"no")<<"\n";
        if(client_screen.left<work.left-1||client_screen.top<work.top-1||client_screen.right>work.right+1||client_screen.bottom>work.bottom+1)throw std::runtime_error("Maximized client overlaps reserved work area");
        for(const auto& [nav,title]:design_pages){invoke_id(nav);if(!until([&]{return heading(title)&&(nav!=182||child(hwnd,5360))&&(nav!=183||child(hwnd,5410));}))throw std::runtime_error("Maximized ASUS reference navigation failed: "+std::to_string(nav));auto viewport=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);RECT area{};if(!viewport||!GetClientRect(viewport,&area))throw std::runtime_error("Maximized ASUS viewport absent");const auto dpi=GetDpiForWindow(hwnd);const double logical=area.right*96.0/dpi/.90;geometry_receipt<<"Maximized 90% page "<<nav<<" ("<<contour::utf8(std::wstring(title))<<") system DPI "<<dpi<<" app 90%, physical viewport "<<area.right<<"x"<<area.bottom<<" logical viewport "<<logical<<"x"<<area.bottom*96.0/dpi/.90<<"\n";if(asus_mode&&logical>=1100&&((nav==182&&(!child(hwnd,25003)||!child(hwnd,25042)||!child(hwnd,25043)))||(nav==183&&(!child(hwnd,25200)||child(hwnd,25003)))))throw std::runtime_error("Maximized 90% ASUS unexpectedly lost approved reference shell");for(HWND control=GetWindow(viewport,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){if(!IsWindowVisible(control))continue;RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1))throw std::runtime_error("Maximized ASUS horizontal overflow");}if(nav==182&&asus_mode&&logical>=1100){auto summary=child(hwnd,25694);RECT r{};GetWindowRect(summary,&r);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&r),2);if(r.bottom>area.bottom+1)throw std::runtime_error("Maximized ASUS 90% native routing table below fold");wchar_t text[128]{};DWORD_PTR got=0;if(!child(hwnd,25203)||!SendMessageTimeoutW(child(hwnd,25203),WM_GETTEXT,128,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)||std::wstring(text)!=L"Выключен")throw std::runtime_error("Routing idle summary does not have complete concise state");}if(nav==183&&asus_mode&&logical>=1100){auto metric_text=[&](int id){wchar_t text[128]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(!ctl||!SendMessageTimeoutW(ctl,WM_GETTEXT,128,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got))return std::wstring{};return std::wstring(text);};if(metric_text(25204)!=L"Доступность"||metric_text(25205)!=L"—"||metric_text(25206)!=L"HTTPS не измерено")throw std::runtime_error("Idle DNS availability metric is clipped or invents a measurement");}check_row_centers(hwnd,nav,"maximized 90% shell",2);check_row_centers(viewport,nav,"maximized 90%",nav==183&&child(hwnd,5410)&&!child(hwnd,25720)?2:nav==181&&child(hwnd,5383)&&!child(hwnd,5432)?1:0);if(nav==182)verify_native_routes(viewport,"maximized 90%");try{snapshot(hwnd,evidence/(L"design-maximized-90-page-"+std::to_wstring(nav)+L".png"),true);}catch(const std::exception& e){geometry_receipt<<"Actual desktop capture unavailable: "<<e.what()<<"; HWND capture follows (not a taskbar image).\n";snapshot(hwnd,evidence/(L"design-maximized-90-window-"+std::to_wstring(nav)+L".png"));}if(nav==183&&child(hwnd,5410)){capture_wide_dns_pages(viewport);verify_dns_region_filter(viewport);
            std::string ledger_before,route_before;{contour::Store fixture(data,true);ledger_before=fixture.get("dns-health-ledger-v1");route_before=fixture.get("runtime-intent-v1");}
            if(!child(hwnd,25443)||!IsWindowEnabled(child(hwnd,25443)))throw std::runtime_error("Controlled DNS availability action absent");invoke_id(25443);HWND health_confirmation=nullptr;
            if(!until([&]{struct C{DWORD pid;HWND found;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,IDNO)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));health_confirmation=c.found;return health_confirmation!=nullptr;}))throw std::runtime_error("Controlled DNS action must request explicit consent");
            PostMessageW(health_confirmation,WM_COMMAND,MAKEWPARAM(IDNO,BN_CLICKED),0);if(!until([&]{return !IsWindow(health_confirmation)&&child(hwnd,25443);}))throw std::runtime_error("Declined DNS availability did not return");{contour::Store fixture(data,true);if(fixture.get("dns-health-ledger-v1")!=ledger_before||fixture.get("runtime-intent-v1")!=route_before)throw std::runtime_error("Declined DNS availability mutated ledger or route");}
            geometry_receipt<<"Actual controlled availability consent declined, no ledger/runtime change.\n";
            auto secure_text=[&](int id){wchar_t value[256]{};DWORD_PTR got=0;auto ctl=child(hwnd,id);if(ctl&&SendMessageTimeoutW(ctl,WM_GETTEXT,256,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got))return std::wstring(value);return std::wstring{};};
            for(const auto& protocol:{L"DoT",L"DoQ"}){
                invoke_id(25441);const auto count=std::wstring(L"провайдеров ")+(std::wstring(protocol)==L"DoT"?L"12":L"3");
                if(!until([&]{return secure_text(5412).find(count)!=std::wstring::npos&&child(hwnd,5410);}))throw std::runtime_error("Secure catalog transport selection unavailable");
                invoke_name(L"Выбрать DNS DNS-AI");if(!until([&]{return secure_text(25442)==std::wstring(L"DNS-AI · ")+protocol;}))throw std::runtime_error("Selected secure protocol not reflected");
                std::string previous_runtime;{contour::Store fixture(data,true);previous_runtime=fixture.get("runtime-intent-v1");}
                invoke_id(5414);if(!until([&]{return child(hwnd,5415)!=nullptr;}))throw std::runtime_error("Protected DNS assignment picker missing");invoke_name(L"Claude");HWND confirmation=nullptr;
                if(!until([&]{struct C{DWORD pid;HWND found;};C c{process.dwProcessId,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,IDYES)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));confirmation=c.found;return confirmation!=nullptr;}))throw std::runtime_error("Protected DNS assignment confirmation absent");
                PostMessageW(confirmation,WM_COMMAND,MAKEWPARAM(IDYES,BN_CLICKED),0);if(!until([&]{return child(hwnd,5410)&&!child(hwnd,5415);}))throw std::runtime_error("Protected DNS assignment did not return");
                {contour::Store fixture(data,true);auto cards=contour::routing_cards(fixture);auto card=std::find_if(cards.begin(),cards.end(),[](const auto& c){return c.name=="Claude";});auto expected_transport=std::wstring(protocol)==L"DoT"?"dot":"doq";if(card==cards.end()||card->provider_id!="dns-ai"||card->dns_transport!=expected_transport||fixture.get("runtime-intent-v1")!=previous_runtime)throw std::runtime_error("Protected DNS exact selection not persisted or runtime changed");}
                invoke_id(5324);
                const auto expected=std::wstring(L"Запустить шлюз выбранного ")+protocol;
                if(!until([&]{return child(hwnd,5325)&&IsWindowEnabled(child(hwnd,5325))&&secure_text(5325)==expected;}))throw std::runtime_error("Selected secure DNS gateway start not available");
                invoke_id(5325);if(!until([&]{return child(hwnd,5115)&&child(hwnd,5116)&&child(hwnd,5117);},20))throw std::runtime_error("Secure native listener missing");
                snapshot(hwnd,evidence/(std::wstring(L"dns-local-gateway-")+protocol+L".png"));invoke_id(5115);
                if(!until([&]{return child(hwnd,5325)&&!child(hwnd,5116);},20))throw std::runtime_error("Secure DNS stop not confirmed");
                invoke_id(5323);if(!until([&]{return child(hwnd,5410)&&!child(hwnd,5325);}))throw std::runtime_error("Secure catalog did not return");
            }
            invoke_id(25441);if(!until([&]{return secure_text(5412).find(L"провайдеров 15")!=std::wstring::npos&&child(hwnd,5114);}))throw std::runtime_error("DoH catalog restore missing");invoke_id(5114);
            if(!until([&]{return secure_text(5114)==L"✓ Выбран DoH";}))throw std::runtime_error("DoH selection restore missing");
            geometry_receipt<<"Actual native DoT and DoQ local gateway via catalog selection, start/stop, no requests; original DoH restored.\n";
            // Actual custom editor: invalid local URL refused, two saved profiles, explicit
            // selection/assignment and gateway listener only. No DNS probes to public hosts.
            invoke_id(5324);if(!until([&]{return child(hwnd,25460)&&child(hwnd,5325);}))throw std::runtime_error("Custom DNS editor entry missing");invoke_id(25460);
            if(!until([&]{return heading(L"Smart DNS")&&child(hwnd,25461)&&child(hwnd,25462)&&child(hwnd,25463)&&child(hwnd,25465)&&child(hwnd,25466);}))throw std::runtime_error("Custom DNS form missing");
            auto fill_custom=[&](int id,const wchar_t* value){DWORD_PTR done=0;auto ctl=child(hwnd,id);if(!ctl||!SendMessageTimeoutW(ctl,WM_SETTEXT,0,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&done)||!done)throw std::runtime_error("Custom DNS field input failed");};
            auto custom_count=[&](std::size_t n){try{contour::Store saved(data,true);return contour::load_custom_dns_profiles(saved).size()==n&&saved.get("runtime-intent-v1")==route_before;}catch(...){return false;}};
            auto answer_custom_dialog=[&](int answer){HWND dialog=nullptr;if(!until([&]{struct C{DWORD pid;HWND found;int answer;};C c{process.dwProcessId,nullptr,answer};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);if(pid==c->pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&GetDlgItem(w,c->answer)){c->found=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.found;return dialog!=nullptr;}))throw std::runtime_error("Custom DNS consent dialog missing");PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(answer,BN_CLICKED),0);if(!until([&]{return !IsWindow(dialog);}))throw std::runtime_error("Custom DNS consent dialog not dismissed");};
            fill_custom(10,L"Owned offline DoH");fill_custom(11,L"https://127.0.0.1/dns-query");invoke_id(25462);
            if(!until([&]{return custom_count(0)&&secure_text(25465).find(L"публичный")!=std::wstring::npos;}))throw std::runtime_error("Custom DNS accepted private endpoint or hid rejection");
            fill_custom(11,L"https://dns.example.com/contour-owned");invoke_id(25462);if(!until([&]{return custom_count(1)&&child(hwnd,25467)&&secure_text(25465).find(L"сохранён")!=std::wstring::npos;}))throw std::runtime_error("Custom DoH actual save missing");
            invoke_id(25463);answer_custom_dialog(IDNO);if(!until([&]{return custom_count(1)&&secure_text(25466)==L"Не проверено";}))throw std::runtime_error("Declined custom DNS probe changed measurement or state");
            if(!until([&]{auto transport=child(hwnd,25461);return transport&&!IsWindowEnabled(transport)&&secure_text(25461)==L"Транспорт своего DNS: DoH · HTTPS";}))throw std::runtime_error("Saved custom transport must be immutable");
            invoke_id(25464);if(!until([&]{auto transport=child(hwnd,25461);if(!transport||!IsWindowEnabled(transport)||secure_text(25461)!=L"Транспорт своего DNS: DoH · HTTPS"||!secure_text(10).empty()||!secure_text(11).empty())return false;Ptr<IUIAutomationElement> element;BOOL enabled=FALSE;return SUCCEEDED(automation->ElementFromHandle(transport,element.put()))&&element.p&&SUCCEEDED(element->get_CurrentIsEnabled(&enabled))&&enabled;}))throw std::runtime_error("New custom DNS form not rebuilt with editable transport");
            invoke_id(25461);if(!until([&]{return secure_text(25461)==L"Транспорт своего DNS: DoT · TLS"&&IsWindowEnabled(child(hwnd,25461));}))throw std::runtime_error("Custom DoT selection missing");
            fill_custom(10,L"Owned offline DoT");fill_custom(11,L"dns.example.net");invoke_id(25462);if(!until([&]{return custom_count(2)&&secure_text(25465).find(L"сохранён")!=std::wstring::npos&&secure_text(25461)==L"Транспорт своего DNS: DoT · TLS"&&!IsWindowEnabled(child(hwnd,25461));}))throw std::runtime_error("Custom DoT actual save missing");
            std::string custom_dot;{contour::Store saved(data,true);auto rows=contour::load_custom_dns_profiles(saved);if(rows[0].transport!="doh"||rows[0].endpoint!="https://dns.example.com/contour-owned"||rows[1].transport!="dot"||rows[1].endpoint!="tls://dns.example.net:853"||!contour::custom_dns_id(rows[1].id))throw std::runtime_error("Custom exact persisted endpoints invalid");custom_dot=rows[1].id;}
            invoke_name(L"Выбрать свой DNS Owned offline DoT");if(!until([&]{return child(hwnd,25470)&&IsWindowEnabled(child(hwnd,25470));}))throw std::runtime_error("Custom saved selection action missing");
            invoke_id(25470);if(!until([&]{return heading(L"Smart DNS")&&child(hwnd,5415);}))throw std::runtime_error("Custom assignment picker or Smart DNS heading absent");snapshot(hwnd,evidence/L"dns-custom-assignment-owned-offline.png");invoke_name(L"Claude");answer_custom_dialog(IDYES);
            if(!until([&]{try{contour::Store saved(data,true);auto cards=contour::routing_cards(saved);auto found=std::find_if(cards.begin(),cards.end(),[&](const auto& c){return c.name=="Claude"&&c.provider_id==custom_dot&&c.dns_transport=="dot";});return found!=cards.end()&&custom_count(2)&&child(hwnd,25470);}catch(...){return false;}}))throw std::runtime_error("Custom card assignment did not persist or runtime changed");
            snapshot(hwnd,evidence/L"dns-custom-profile-owned-offline.png");
            // Actual selected custom DoT gateway listener starts without any target request.
            invoke_id(183);if(!until([&]{return child(hwnd,5410)&&child(hwnd,25441);}))throw std::runtime_error("Custom catalog return missing");
            invoke_id(5324);if(!until([&]{return child(hwnd,5325)&&secure_text(5325)==L"Запустить шлюз выбранного DoT";}))throw std::runtime_error("Selected custom local gateway unavailable");
            invoke_id(5325);if(!until([&]{return child(hwnd,5115)&&child(hwnd,5116);},20))throw std::runtime_error("Custom local gateway listener not confirmed");snapshot(hwnd,evidence/L"dns-custom-gateway-owned-offline.png");invoke_id(5115);if(!until([&]{return child(hwnd,5325)&&!child(hwnd,5116);},20))throw std::runtime_error("Custom local gateway stop unconfirmed");invoke_id(5323);
            // Restore the original built-in assignment explicitly, then remove both offline fixtures.
            if(!until([&]{return child(hwnd,5410)&&child(hwnd,25441);}))throw std::runtime_error("Custom catalog restore missing");
            invoke_id(25441);if(!until([&]{return secure_text(5412).find(L"провайдеров 3")!=std::wstring::npos;}))throw std::runtime_error("Restore built-in DoQ catalog missing");
            invoke_name(L"Выбрать DNS DNS-AI");if(!until([&]{auto assign=child(hwnd,5414);return secure_text(25442)==L"DNS-AI · DoQ"&&assign&&IsWindowEnabled(assign);}))throw std::runtime_error("Restore built-in DoQ selection not applied before assignment");
            invoke_id(5414);if(!until([&]{return child(hwnd,5415)!=nullptr;}))throw std::runtime_error("Restore built-in assignment picker missing after exact selection");invoke_name(L"Claude");answer_custom_dialog(IDYES);
            if(!until([&]{try{contour::Store saved(data,true);auto cards=contour::routing_cards(saved);auto card=std::find_if(cards.begin(),cards.end(),[](const auto& c){return c.name=="Claude";});return card!=cards.end()&&card->provider_id=="dns-ai"&&card->dns_transport=="doq"&&custom_count(2)&&child(hwnd,5410)&&!child(hwnd,5415);}catch(...){return false;}}))throw std::runtime_error("Restore built-in exact assignment or unchanged runtime not confirmed");
            invoke_id(25441);if(!until([&]{return secure_text(5412).find(L"провайдеров 16")!=std::wstring::npos&&child(hwnd,5114);}))throw std::runtime_error("Custom DoH catalog did not include saved profile");invoke_id(5114);
            if(!until([&]{return secure_text(5114)==L"✓ Выбран DoH";}))throw std::runtime_error("Restore built-in DoH selection missing before custom deletion");
            invoke_id(5324);if(!until([&]{return child(hwnd,25460)&&child(hwnd,5325)&&IsWindowEnabled(child(hwnd,25460));}))throw std::runtime_error("Custom editor entry missing before fixture removal");invoke_id(25460);if(!until([&]{auto erase=child(hwnd,25469);return erase&&IsWindowEnabled(erase)&&secure_text(25469)==L"Удалить свой DNS Owned offline DoH";}))throw std::runtime_error("Custom first fixture removal control missing");
            invoke_id(25469);answer_custom_dialog(IDYES);if(!until([&]{return custom_count(1)&&child(hwnd,25469)&&IsWindowEnabled(child(hwnd,25469))&&secure_text(25469)==L"Удалить свой DNS Owned offline DoT";}))throw std::runtime_error("Custom first fixture removal failed");
            invoke_id(25469);answer_custom_dialog(IDYES);if(!until([&]{return custom_count(0)&&!child(hwnd,25469);}))throw std::runtime_error("Custom second fixture removal failed");
            invoke_id(183);if(!until([&]{return child(hwnd,5410)&&secure_text(5412).find(L"провайдеров 15")!=std::wstring::npos;}))throw std::runtime_error("Original catalog not restored");
            geometry_receipt<<"Actual custom DoH/DoT editor and assignment under Smart DNS heading, private URL denial, DPAPI reopen, explicit selection/assignment, declined probe, actual local listener start/stop, deletion and runtime unchanged; owned offline fixture only.\n";}}

        // Actual light theme on the same maximized 90% native catalog, then restore dark.
        invoke_id(190);if(!until([&]{return heading(L"Настройки")&&child(hwnd,5364);}))throw std::runtime_error("DNS theme verification settings unavailable");invoke_name(L"Светлая");if(!until([&]{try{contour::Store saved(data,true);return saved.get("theme")=="light";}catch(...){return false;}}))throw std::runtime_error("Light theme not applied");
        invoke_id(183);if(!until([&]{return heading(L"Smart DNS")&&child(hwnd,5410);}))throw std::runtime_error("Light DNS catalog missing");{auto view=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);auto icons=actual_provider_marks(view,true);if(icons.empty())throw std::runtime_error("Light DNS provider marks missing");for(std::size_t i=0;i<icons.size();++i)verify_provider_mark(icons[i].first,i);snapshot(hwnd,evidence/L"dns-provider-max90-light.png");}
        invoke_id(190);if(!until([&]{return heading(L"Настройки")&&child(hwnd,5364);}))throw std::runtime_error("Restore dark theme settings unavailable");invoke_name(L"Тёмная");if(!until([&]{try{contour::Store saved(data,true);return saved.get("theme")=="dark";}catch(...){return false;}}))throw std::runtime_error("Dark theme not restored");
        invoke_id(181);if(!until([&]{return heading(L"Сканер серверов")&&child(hwnd,5304);}))throw std::runtime_error("Maximized scanner source tab missing");invoke_id(5304);if(!until([&]{return heading(L"Сканер серверов")&&child(hwnd,5302)&&child(hwnd,5303)&&child(hwnd,5304)&&child(hwnd,4677)&&!child(hwnd,5301)&&child(hwnd,25093)&&child(hwnd,25100);}))throw std::runtime_error("Maximized Sources lost dedicated scanner workspace");
        {auto view=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);RECT area{},row{};if(!view||!GetClientRect(view,&area)||!GetWindowRect(child(hwnd,25100),&row))throw std::runtime_error("Maximized source row geometry absent");MapWindowPoints(nullptr,view,reinterpret_cast<POINT*>(&row),2);geometry_receipt<<"Maximized 90% Sources first real row "<<row.top<<".."<<row.bottom<<" viewport "<<area.bottom<<"\n";if(asus_mode&&(row.top<0||row.bottom>area.bottom))throw std::runtime_error("Maximized Source catalog first row below fold");RECT sixth{};if(!child(hwnd,25105)||!GetWindowRect(child(hwnd,25105),&sixth))throw std::runtime_error("Maximized source sixth row unavailable");MapWindowPoints(nullptr,view,reinterpret_cast<POINT*>(&sixth),2);geometry_receipt<<"Maximized Sources sixth real row "<<sixth.top<<".."<<sixth.bottom<<" viewport "<<area.bottom<<"\n";if(asus_mode&&(sixth.top<0||sixth.bottom>area.bottom))throw std::runtime_error("Maximized Source catalog should show six real rows");}check_row_centers(FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr),181,"maximized 90% Sources",6);snapshot(hwnd,evidence/L"source-catalog-maximized-90.png",true);
        PostMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);if(!until([&]{return !IsZoomed(hwnd)&&child(hwnd,100)==stable_asus_nav&&child(hwnd,227)==stable_asus_footer;}))throw std::runtime_error("Maximized ASUS native restore failed");auto prior_source_tab=child(hwnd,5304);SetWindowPos(hwnd,HWND_TOP,10,10,660,520,SWP_SHOWWINDOW);
        if(!until([&]{RECT r{};return GetWindowRect(hwnd,&r)&&r.right-r.left==660&&r.bottom-r.top==520&&heading(L"Сканер серверов")&&child(hwnd,5302)&&child(hwnd,5303)&&child(hwnd,5304)&&child(hwnd,5304)!=prior_source_tab&&child(hwnd,4677)&&child(hwnd,25093);}))throw std::runtime_error("Compact Sources tabs unavailable");{auto view=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);RECT area{},second{};if(!view||!GetClientRect(view,&area)||!child(hwnd,25101)||!GetWindowRect(child(hwnd,25101),&second))throw std::runtime_error("Compact source second row unavailable");MapWindowPoints(nullptr,view,reinterpret_cast<POINT*>(&second),2);geometry_receipt<<"Compact 90% Sources second row "<<second.top<<".."<<second.bottom<<" viewport "<<area.bottom<<"\n";if(second.top<0||second.bottom>area.bottom)throw std::runtime_error("Compact Source catalog should show two real rows");}check_row_centers(FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr),181,"compact 90% Sources",2);snapshot(hwnd,evidence/L"source-catalog-compact-90.png");
        // Additional actual 660x520 window at the user's 90% scale. No fixture network actions; only normal navigation.
        for(const auto& [nav,title]:design_pages){invoke_id(nav);if(!until([&]{RECT bounds{};return heading(title)&&GetWindowRect(hwnd,&bounds)&&bounds.right-bounds.left==660&&bounds.bottom-bounds.top==520;}))throw std::runtime_error("Compact 90% navigation/size failed: "+std::to_string(nav));
            auto view=FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr);RECT area{};if(!view||!GetClientRect(view,&area))throw std::runtime_error("Compact 90% viewport absent");const auto dpi=GetDpiForWindow(hwnd);geometry_receipt<<"Compact 90% page "<<nav<<" ("<<contour::utf8(std::wstring(title))<<") system DPI "<<dpi<<" app 90%, physical viewport "<<area.right<<"x"<<area.bottom<<"\n";
            for(HWND control=GetWindow(view,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT)){if(!IsWindowVisible(control))continue;RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,view,reinterpret_cast<POINT*>(&r),2);if(r.top<area.bottom&&r.bottom>0&&(r.left<-1||r.right>area.right+1))throw std::runtime_error("Compact 90% horizontal overflow: "+std::to_string(nav));}
            check_row_centers(hwnd,nav,"compact 90% shell",2);check_row_centers(view,nav,"compact 90%",0);if(nav==182)verify_native_routes(view,"compact 90%");snapshot(hwnd,evidence/(L"design-compact-90-page-"+std::to_wstring(nav)+L".png"));if(nav==183)capture_compact_dns_pages(view);
        }
        SetWindowPos(hwnd,HWND_TOP,10,10,1069,650,SWP_SHOWWINDOW);
        invoke_id(182);if(!until([&]{return heading(L"Маршрутизация")&&child(hwnd,25710)&&child(hwnd,25706);}))throw std::runtime_error("Scoped Routing check actions absent");verify_native_routes(FindWindowExW(hwnd,nullptr,L"ContourViewport",nullptr),"owned route check before consent");
        auto route_check_saved=[&]{contour::Store data_store(data,true);return std::array<std::string,3>{data_store.get("routing-cards-dpapi-v1"),data_store.get("runtime-intent-v1"),data_store.get("dpi-options-v2")};};const auto route_before_check=route_check_saved();
        for(int action:{25710,25706}){if(!until([&]{auto ctl=child(hwnd,action);return ctl&&IsWindowEnabled(ctl);}))throw std::runtime_error("Scoped check unavailable on idle owned fixture");invoke_id(action);HWND dialog=nullptr;if(!until([&]{struct C{DWORD pid;HWND result=nullptr;};C c{process.dwProcessId};EnumWindows([](HWND w,LPARAM lp){auto& c=*reinterpret_cast<C*>(lp);DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t title[128]{},cls[32]{};GetWindowTextW(w,title,128);GetClassNameW(w,cls,32);if(pid==c.pid&&IsWindowVisible(w)&&std::wstring(cls)==L"#32770"&&std::wstring(title)==L"Проверка правил"&&GetDlgItem(w,IDNO)){c.result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));dialog=c.result;return dialog!=nullptr;}))throw std::runtime_error("Scoped Routing explicit consent missing");struct Text{std::wstring value;};Text offered;EnumChildWindows(dialog,[](HWND w,LPARAM lp){auto& value=*reinterpret_cast<Text*>(lp);wchar_t text[1024]{};DWORD_PTR got=0;if(SendMessageTimeoutW(w,WM_GETTEXT,1024,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,500,&got)&&got)value.value+=text;return TRUE;},reinterpret_cast<LPARAM>(&offered));if(offered.value.find(L"не к Edge")==std::wstring::npos||offered.value.find(L"Активный маршрут не меняется")==std::wstring::npos||offered.value.find(L"известных доменов")==std::wstring::npos)throw std::runtime_error("Routing consent lacks actual diagnostic scope and EXE limitation");PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(IDNO,BN_CLICKED),0);if(!until([&]{auto note=child(hwnd,25711);wchar_t text[160]{};DWORD_PTR got=0;return !IsWindow(dialog)&&note&&SendMessageTimeoutW(note,WM_GETTEXT,160,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&got)&&std::wstring(text)==L"Проверка отменена до отправки запросов";}))throw std::runtime_error("Declined Routing check did not return exact no-request state");if(route_check_saved()!=route_before_check)throw std::runtime_error("Declined Routing check mutated card/runtime/profile");}
        snapshot(hwnd,evidence/L"routing-owned-check-declined.png");geometry_receipt<<"Actual selected/all Routing explicit scoped check consent declined, card/runtime/profile unchanged; no public requests.\n";
        geometry_receipt.flush();invoke_id(190);if(!until([&]{return heading(L"Настройки")&&child(hwnd,5365)!=nullptr;}))throw std::runtime_error("Restore scale control absent");auto previous_scale=child(hwnd,5365);invoke_id(5365);if(!until([&]{try{contour::Store saved(data,true);auto current=child(hwnd,5365);return current&&current!=previous_scale&&std::abs(std::stod(saved.get("zoom"))-1.0)<.001;}catch(...){return false;}}))throw std::runtime_error("Could not restore default app scale and redraw");
        invoke_id(184);if(!until([&]{return heading(L"Локальный шлюз · ByeDPI")&&child(hwnd,274);}))throw std::runtime_error("DPI Start panel missing");
        invoke_id(5342);if(!until([&]{return child(hwnd,5342)&&!child(hwnd,274);}))throw std::runtime_error("DPI strategy panel did not open");
        invoke_id(5340);if(!until([&]{return child(hwnd,274)!=nullptr;}))throw std::runtime_error("DPI Start panel did not restore");
        invoke_id(181);if(!until([&]{return child(hwnd,5304)!=nullptr;}))throw std::runtime_error("Scanner sources tab absent");invoke_id(5304);
        if(!until([&]{return child(hwnd,25080)&&child(hwnd,25081)&&child(hwnd,25084)&&child(hwnd,25088)&&IsWindowEnabled(child(hwnd,25088));},20))throw std::runtime_error("Sources catalog unavailable after cache read");
        auto source_text=[&](int id){wchar_t buffer[512]{};DWORD_PTR result=0;auto ctrl=child(hwnd,id);if(!ctrl||!SendMessageTimeoutW(ctrl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(buffer),SMTO_ABORTIFHUNG,1000,&result))return std::wstring{};return std::wstring(buffer);};
        auto source_selection=[&]()->contour::Json{try{contour::Store saved(data,true);auto selected=contour::Json::parse(saved.get("source-selection-v1"));if(selected.is_array())return selected;}catch(...){}return nullptr;};
        auto source_count_matches=[&](std::size_t count){auto selected=source_selection();return selected.is_array()&&selected.size()==count&&source_text(25093).ends_with(L"выбрано "+std::to_wstring(count));};
        invoke_id(25088);if(!until([&]{auto selected=source_selection();return selected.is_array()&&selected.size()>=20&&source_count_matches(selected.size())&&source_text(25093).find(L"из "+std::to_wstring(selected.size())+L" ·")!=std::wstring::npos&&source_text(25100).starts_with(L"✓ ");}))throw std::runtime_error("Select all registry sources not persisted and rendered");
        const auto first_source=source_text(25100);invoke_id(25091);if(!until([&]{return source_text(25093).starts_with(L"11–20")&&source_text(25100).starts_with(L"✓ ")&&source_text(25100)!=first_source;}))throw std::runtime_error("Source catalog page navigation failed");
        invoke_id(25089);if(!until([&]{return source_count_matches(0)&&source_text(25093).starts_with(L"11–20")&&source_text(25100).starts_with(L"○ ");}))throw std::runtime_error("Clear selected sources not persisted and rendered");
        invoke_id(25100);if(!until([&]{return source_count_matches(1)&&source_text(25100).starts_with(L"✓ ");}))throw std::runtime_error("Single Source switch not persisted");
        const auto selected_source=source_selection();invoke_id(25081);if(!until([&]{return child(hwnd,25081)&&!child(hwnd,25088)&&child(hwnd,25451)&&child(hwnd,25452);}))throw std::runtime_error("Source results and rating sort unavailable");
        auto rating_text=[&](int id){wchar_t text[512]{};DWORD_PTR count=0;auto ctl=child(hwnd,id);if(!ctl||!SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(text),SMTO_ABORTIFHUNG,1000,&count))return std::wstring{};return std::wstring(text);};
        if(!until([&]{return child(hwnd,25451)&&IsWindowEnabled(child(hwnd,25451))&&rating_text(25452)==L"1–2 из 2"&&rating_text(25453).find(L"50% · 1/2")!=std::wstring::npos;}))throw std::runtime_error("Actual protected offline rating fixture not displayed");
        for(int mode=1;mode<=3;++mode){invoke_id(25451);if(!until([&]{return reinterpret_cast<UINT_PTR>(GetPropW(child(hwnd,25451),L"Contour.ScannerRatingMode"))==static_cast<UINT_PTR>(mode+1)&&rating_text(25452)==(mode==1?L"1–2 из 2":L"1–1 из 1")&&(mode==3?!child(hwnd,25453):child(hwnd,25453)!=nullptr);}))throw std::runtime_error("Actual source historical rating sort/filter mismatch");}invoke_id(25451);if(!until([&]{return rating_text(25452)==L"1–2 из 2";}))throw std::runtime_error("Source sort restore missing");snapshot(hwnd,evidence/L"scanner-owned-offline-rating.png");
        // Actual scroll into view; screenshot must include the real rated row, not only the toolbar.
        bool rating_in_view=false;RECT rating_rect{},rating_view{};for(unsigned attempt=0;attempt<60;++attempt){auto row=child(hwnd,25453);if(!row||!IsWindowVisible(row))throw std::runtime_error("Owned source rating row lost before scrolling");GetWindowRect(row,&rating_rect);GetWindowRect(GetParent(row),&rating_view);if(rating_rect.top>=rating_view.top+55&&rating_rect.bottom<=rating_view.bottom-12){rating_in_view=true;break;}DWORD_PTR moved=0;if(!SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(rating_rect.top<rating_view.top+55?SB_LINEUP:SB_LINEDOWN,0),0,SMTO_ABORTIFHUNG,1000,&moved))throw std::runtime_error("Rating row native scrolling failed");std::this_thread::sleep_for(std::chrono::milliseconds(50));}
        if(!rating_in_view||rating_text(25453).find(L"50% · 1/2")==std::wstring::npos)throw std::runtime_error("Owned test rating row not actually visible");
        snapshot(hwnd,evidence/L"scanner-owned-offline-rating-row.png");geometry_receipt<<"Actual owned offline rating row visible: y="<<rating_rect.top-rating_view.top<<".." <<rating_rect.bottom-rating_view.top<<" / viewport "<<rating_view.bottom-rating_view.top<<"; 50% · 1/2.\n";DWORD_PTR rating_scroll=0;SendMessageTimeoutW(hwnd,WM_VSCROLL,MAKEWPARAM(SB_TOP,0),0,SMTO_ABORTIFHUNG,1000,&rating_scroll);
        geometry_receipt<<"Owned offline synthetic rating fixture only: real source history UI, positive and absent rating filter, no candidate contact.\n";invoke_id(25080);
        if(!until([&]{return child(hwnd,25088)&&source_count_matches(1)&&source_text(25100).starts_with(L"✓ ");}))throw std::runtime_error("Source selection view not restored");snapshot(hwnd,evidence/L"source-catalog-controlled-selection.png");
        // Persist a single source across the real normal restart, without performing any fetch/probe.
        if(!reference_display.restore(&geometry_receipt))throw std::runtime_error("Disposable CI display mode was not restored");geometry_receipt.flush();
        PostMessageW(hwnd,WM_COMMAND,9103,0);
        if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("App did not exit");
        DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);if(exit!=0)throw std::runtime_error("App exit was not clean");
        CloseHandle(process.hProcess);process.hProcess=nullptr;
        if(!std::filesystem::exists(data/L"contour.sqlite3"))throw std::runtime_error("GUI result database missing");
        if(!CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Restart Contour");
        CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;
        if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("No restarted window");
        invoke_id(103);std::this_thread::sleep_for(std::chrono::milliseconds(250));
        invoke_name(L"CI project");
        if(!until([&]{return child(hwnd,400)!=nullptr;}))throw std::runtime_error("Persisted project did not open in app");
        snapshot(hwnd,evidence/L"07-persisted-project.png");
        auto reopen_sources=[&]{invoke_id(181);if(!until([&]{return child(hwnd,5304)!=nullptr;}))throw std::runtime_error("Restarted scanner sources tab absent");invoke_id(5304);if(!until([&]{return child(hwnd,25088)&&child(hwnd,25093);}))throw std::runtime_error("Restarted source catalog unavailable");};
        reopen_sources();if(!until([&]{return source_selection()==selected_source&&source_count_matches(1);}))throw std::runtime_error("Selected source identity not restored after normal restart");
        invoke_id(25091);if(!until([&]{return source_text(25093).starts_with(L"11–20")&&source_text(25100).starts_with(L"✓ ");}))throw std::runtime_error("Selected source checkbox not restored on its catalog page");
        invoke_id(25089);if(!until([&]{return source_count_matches(0)&&source_text(25100).starts_with(L"○ ");}))throw std::runtime_error("Empty source selection not persisted");
        PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Restarted app did not close");CloseHandle(process.hProcess);process.hProcess=nullptr;
        if(!CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Restart with empty source selection");CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("Empty source restart window unavailable");
        reopen_sources();if(!until([&]{return source_count_matches(0)&&source_text(25100).starts_with(L"○ ");}))throw std::runtime_error("Empty source selection not restored after restart");snapshot(hwnd,evidence/L"source-catalog-empty-restarted.png");
        PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Empty source restart app did not close");CloseHandle(process.hProcess);process.hProcess=nullptr;
        // Legacy preview recovery marker deliberately has no baseline. No UAC/network action: the real UI must retain the guard.
        auto legacy_data=evidence/L"LegacyRecoveryData";{contour::Store legacy(legacy_data);legacy.set("system-route-pending-v1","1");legacy.set("system-route-recovery-v1","");legacy.set("runtime-intent-v1","{\"routing\":false,\"dpi\":false,\"restore\":false}");}
        std::wstring recovery_command=L"\""+std::wstring(argv[1])+L"\" --data-dir \""+legacy_data.wstring()+L"\"";
        if(!CreateProcessW(argv[1],recovery_command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Legacy recovery UI launch");CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("Legacy recovery UI unavailable");
        invoke_id(182);if(!until([&]{return child(hwnd,25060)&&child(hwnd,25061)&&child(hwnd,25062)&&child(hwnd,25063)&&child(hwnd,25064)&&!IsWindowEnabled(child(hwnd,25064));}))throw std::runtime_error("Legacy recovery read-only actions unavailable");{contour::Store saved(legacy_data,true);if(saved.get("system-route-pending-v1")!="1")throw std::runtime_error("Legacy recovery guard cleared without baseline");}snapshot(hwnd,evidence/L"design-legacy-recovery-blocked.png");PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Legacy recovery UI did not close");CloseHandle(process.hProcess);process.hProcess=nullptr;
        {contour::Store saved(legacy_data,true);if(saved.get("system-route-pending-v1")!="1")throw std::runtime_error("Legacy recovery guard changed after exit");}
        // Real passive startup wait, no enabled cards: no elevation can occur, and
        // manual OFF cancels the saved intent. Simulated power notification is not physical sleep.
        auto restore_data=evidence/L"OwnedRestoreWaitData";{contour::Store fixture(restore_data);fixture.set("runtime-intent-v1","{\"routing\":true,\"dpi\":false,\"restore\":true}");}
        std::wstring restore_command=L"\""+std::wstring(argv[1])+L"\" --data-dir \""+restore_data.wstring()+L"\"";
        if(!CreateProcessW(argv[1],restore_command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Passive restore UI launch");CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("Passive restore UI absent");
        invoke_id(182);auto restore_note_text=[&]{wchar_t value[512]{};DWORD_PTR got=0;auto ctl=child(hwnd,25471);if(ctl)SendMessageTimeoutW(ctl,WM_GETTEXT,512,reinterpret_cast<LPARAM>(value),SMTO_ABORTIFHUNG,1000,&got);return std::wstring(value);};
        if(!until([&]{return child(hwnd,25472)&&IsWindowEnabled(child(hwnd,25472))&&restore_note_text().find(L"ожидает включённых карточек")!=std::wstring::npos;},20))throw std::runtime_error("Actual saved restore intent did not enter passive wait");
        {contour::Store fixture(restore_data,true);auto intent=contour::Json::parse(fixture.get("runtime-intent-v1"));if(!intent.value("routing",false)||fixture.get("system-route-pending-v1")=="1")throw std::runtime_error("Passive wait mutated network marker");}
        snapshot(hwnd,evidence/L"route-restore-owned-wait.png");invoke_id(25472);
        if(!until([&]{try{contour::Store fixture(restore_data,true);return !contour::Json::parse(fixture.get("runtime-intent-v1")).value("routing",true)&&fixture.get("system-route-pending-v1")!="1"&&!child(hwnd,25472);}catch(...){return false;}}))throw std::runtime_error("Manual OFF did not cancel real pending restoration");
        SendMessageW(hwnd,WM_POWERBROADCAST,PBT_APMSUSPEND,0);SendMessageW(hwnd,WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC,0);SendMessageW(hwnd,WM_POWERBROADCAST,PBT_APMRESUMESUSPEND,0);
        if(!until([&]{return restore_note_text().find(L"После сна: маршрутизация выключена")!=std::wstring::npos&&!child(hwnd,25472);}))throw std::runtime_error("Simulated resume revived explicitly disabled route");
        std::this_thread::sleep_for(std::chrono::milliseconds(1600));{contour::Store fixture(restore_data,true);if(contour::Json::parse(fixture.get("runtime-intent-v1")).value("routing",true)||fixture.get("system-route-pending-v1")=="1"||child(hwnd,25472))throw std::runtime_error("Cancelled restore returned after timer/resume");}
        snapshot(hwnd,evidence/L"route-restore-owned-cancel-resume.png");std::ofstream(evidence/L"route-restore-ui.txt")<<"Actual UI saved restore intent waited with no enabled cards, manual OFF persisted and cancelled timer; simulated WM_POWERBROADCAST suspend/resume did not start route. No UAC/network mutation; actual physical sleep not claimed.\n";
        PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Passive restore app did not close");CloseHandle(process.hProcess);process.hProcess=nullptr;
        // Fresh portable config: exact hidden startup command, no visible top-level show event, actual tray callback/manual relaunch.
        auto hidden_data=evidence/(L"HiddenStartData-"+std::to_wstring(GetCurrentProcessId()));if(std::filesystem::exists(hidden_data))throw std::runtime_error("Fresh hidden-start fixture directory already exists");
        {HiddenStartWatch watcher;std::wstring hidden_command=L"\""+std::wstring(argv[1])+L"\" --tray --data-dir \""+hidden_data.wstring()+L"\"";if(!CreateProcessW(argv[1],hidden_command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("Hidden start process launch");hidden_watch_pid=process.dwProcessId;CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);hwnd=nullptr;
            if(!until([&]{watcher.pump();hwnd=window_for(process.dwProcessId,false);return hwnd!=nullptr;}))throw std::runtime_error("Hidden startup HWND absent");for(int i=0;i<12;++i){watcher.pump();if(IsWindowVisible(hwnd)||hidden_watch_shown.load())throw std::runtime_error("Hidden startup displayed top-level window before tray activation");std::this_thread::sleep_for(std::chrono::milliseconds(75));}watcher.pump();if(hidden_watch_shown.load())throw std::runtime_error("Hidden startup top-level show event observed");
            {contour::Store fresh(hidden_data,true);if(std::abs(std::stod(fresh.get("zoom"))-.90)>.001)throw std::runtime_error("Fresh config default is not 90 percent");}NOTIFYICONIDENTIFIER ident{sizeof(ident)};ident.hWnd=hwnd;ident.uID=1;RECT icon{};const bool shell_icon=SUCCEEDED(Shell_NotifyIconGetRect(&ident,&icon));hidden_watch_pid=0;SendMessageW(hwnd,WM_APP+12,0,NIN_SELECT);SendMessageW(hwnd,WM_APP+12,0,WM_LBUTTONUP);if(!until([&]{return IsWindowVisible(hwnd);}))throw std::runtime_error("Hidden startup tray activation did not restore window");
            PostMessageW(hwnd,WM_SYSCOMMAND,SC_CLOSE,0);if(!until([&]{return !IsWindowVisible(hwnd)&&WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT;}))throw std::runtime_error("Native caption close did not preserve hidden tray process");
            std::wstring manual=L"\""+std::wstring(argv[1])+L"\" --data-dir \""+hidden_data.wstring()+L"\"";PROCESS_INFORMATION second{};if(!CreateProcessW(argv[1],manual.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&second))throw std::runtime_error("Manual re-open process launch");CloseHandle(second.hThread);if(WaitForSingleObject(second.hProcess,10000)!=WAIT_OBJECT_0){TerminateProcess(second.hProcess,3);CloseHandle(second.hProcess);throw std::runtime_error("Manual re-open did not hand off to exact existing instance");}DWORD code=1;GetExitCodeProcess(second.hProcess,&code);CloseHandle(second.hProcess);if(code||!until([&]{return IsWindowVisible(hwnd)&&window_for(process.dwProcessId)==hwnd;}))throw std::runtime_error("Manual re-open failed to restore original hidden instance");
            std::ofstream(evidence/L"hidden-start-entry-point.txt")<<"Actual fresh --tray startup at 90%; no EVENT_OBJECT_SHOW for top-level window before activation; actual shell icon rectangle "<<(shell_icon?"observed":"unavailable")<<"; tray callback restores; native caption close hides; manual second launch restores same process. Physical click/sign-in not claimed.\n";
            if(!until([&]{auto actual=child(hwnd,226);return IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&window_for(process.dwProcessId)==hwnd&&actual&&IsWindowVisible(actual);}))throw std::runtime_error("Restored original HWND did not expose actual overview controls");
            if(!RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW|RDW_FRAME))throw std::runtime_error("Restored actual HWND redraw failed");
            using Flush=HRESULT(WINAPI*)();if(auto module=LoadLibraryW(L"dwmapi.dll")){if(auto flush=reinterpret_cast<Flush>(GetProcAddress(module,"DwmFlush"))){flush();std::this_thread::sleep_for(std::chrono::milliseconds(120));flush();}FreeLibrary(module);}else std::this_thread::sleep_for(std::chrono::milliseconds(150));
            snapshot(hwnd,evidence/L"design-hidden-start-restored.png");PostMessageW(hwnd,WM_COMMAND,9103,0);if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Hidden startup app did not exit");CloseHandle(process.hProcess);process.hProcess=nullptr;
        }
        std::ofstream receipt(evidence/L"ui-entry-point.txt");receipt<<"PASS: Contour.exe launch, four real tabs via UI Automation Invoke, input via Value, explicit ownership Toggle, loopback HTTP diagnostic, completed GUI task, in-app report facts, no child processes in diagnostic path, independent input state, persisted project after normal restart and clean exit.\n";
        std::cout<<"PASS GUI entry point and UI Automation; PNGs in evidence directory\n";CoUninitialize();return 0;
    }catch(const std::exception& e) {
        if(hwnd)PostMessageW(hwnd,WM_COMMAND,9103,0);
        if(process.hProcess){if(WaitForSingleObject(process.hProcess,5000)!=WAIT_OBJECT_0)TerminateProcess(process.hProcess,3);CloseHandle(process.hProcess);}
        std::cerr<<"FAIL UI "<<e.what()<<"\n";return 1;
    }
}
