#include "loopback.hpp"
#include <windows.h>
#include <ole2.h>
#include <uiautomation.h>
#include <wincodec.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <functional>
template<class T>struct Ptr {
    T* p=nullptr;~Ptr(){if(p)p->Release();}T* operator->()const{return p;}T** put(){if(p){p->Release();p=nullptr;}return &p;}
    Ptr()=default;Ptr(const Ptr&)=delete;Ptr& operator=(const Ptr&)=delete;
};
void check(HRESULT hr,const char* label){if(FAILED(hr))throw std::runtime_error(std::string(label)+" HRESULT "+std::to_string(static_cast<unsigned>(hr)));}
HWND child(HWND parent,int id){struct Context{int id;HWND result;};Context c{id,nullptr};EnumChildWindows(parent,[](HWND w,LPARAM p){auto* c=reinterpret_cast<Context*>(p);if(GetDlgCtrlID(w)==c->id){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));return c.result;}
HWND window_for(DWORD pid){struct C{DWORD pid;HWND result;};C c{pid,nullptr};EnumWindows([](HWND w,LPARAM p){auto* c=reinterpret_cast<C*>(p);DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(pid==c->pid&&IsWindowVisible(w)&&GetWindow(w,GW_OWNER)==nullptr){c->result=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&c));return c.result;}
bool until(const std::function<bool()>& predicate,int seconds=10){auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);do{if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(100));}while(std::chrono::steady_clock::now()<end);return false;}
void snapshot(HWND hwnd,const std::filesystem::path& path) {
    RECT r{};GetWindowRect(hwnd,&r);int w=r.right-r.left,h=r.bottom-r.top;
    auto dc=GetDC(hwnd);auto memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,w,h);auto old=SelectObject(memory,bitmap);
    if(!PrintWindow(hwnd,memory,2))throw std::runtime_error("PrintWindow failed");
    Ptr<IWICImagingFactory> f;check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(f.put())),"WIC");
    Ptr<IWICBitmap> image;check(f->CreateBitmapFromHBITMAP(bitmap,nullptr,WICBitmapIgnoreAlpha,image.put()),"WIC bitmap");
    Ptr<IWICStream> stream;check(f->CreateStream(stream.put()),"WIC stream");check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE),"PNG file");
    Ptr<IWICBitmapEncoder> encoder;check(f->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()),"PNG encoder");check(encoder->Initialize(stream.p,WICBitmapEncoderNoCache),"encoder init");
    Ptr<IWICBitmapFrameEncode> frame;check(encoder->CreateNewFrame(frame.put(),nullptr),"PNG frame");check(frame->Initialize(nullptr),"frame init");
    check(frame->SetSize(static_cast<UINT>(w),static_cast<UINT>(h)),"frame size");WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;check(frame->SetPixelFormat(&format),"pixel format");
    check(frame->WriteSource(image.p,nullptr),"write PNG");check(frame->Commit(),"frame commit");check(encoder->Commit(),"PNG commit");
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(hwnd,dc);
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=3)return 2;
    PROCESS_INFORMATION process{};HWND hwnd=nullptr;
    try {
        check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM");LoopbackFixture fixture;
        auto evidence=std::filesystem::absolute(argv[2]);std::filesystem::create_directories(evidence);
        auto data=evidence/L"Data";std::wstring command=L"\""+std::wstring(argv[1])+L"\" --data-dir \""+data.wstring()+L"\"";
        STARTUPINFOW startup{sizeof(startup)};
        if(!CreateProcessW(argv[1],command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))throw std::runtime_error("CreateProcess Contour");
        CloseHandle(process.hThread);WaitForInputIdle(process.hProcess,10000);
        if(!until([&]{hwnd=window_for(process.dwProcessId);return hwnd!=nullptr;}))throw std::runtime_error("No Contour window");
        ShowWindow(hwnd,SW_RESTORE);SetWindowPos(hwnd,HWND_TOP,10,10,1069,650,SWP_SHOWWINDOW);SetForegroundWindow(hwnd);
        Ptr<IUIAutomation> automation;check(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.put())),"UI Automation");
        auto invoke_hwnd=[&](HWND control) {
            if(!control)throw std::runtime_error("Control missing");
            Ptr<IUIAutomationElement> element;check(automation->ElementFromHandle(control,element.put()),"element from control");
            Ptr<IUIAutomationInvokePattern> invoke;check(element->GetCurrentPatternAs(UIA_InvokePatternId,__uuidof(IUIAutomationInvokePattern),reinterpret_cast<void**>(invoke.put())),"Invoke provider");
            check(invoke->Invoke(),"Invoke action");
        };
        for(int tab=0;tab<4;++tab) {
            invoke_hwnd(child(hwnd,100+tab));std::this_thread::sleep_for(std::chrono::milliseconds(250));
            snapshot(hwnd,evidence/(L"0"+std::to_wstring(tab+1)+L"-screen.png"));
        }
        invoke_hwnd(child(hwnd,100));std::this_thread::sleep_for(std::chrono::milliseconds(200));
        auto edit=child(hwnd,10);Ptr<IUIAutomationElement> input;check(automation->ElementFromHandle(edit,input.put()),"input element");
        Ptr<IUIAutomationValuePattern> value;check(input->GetCurrentPatternAs(UIA_ValuePatternId,__uuidof(IUIAutomationValuePattern),reinterpret_cast<void**>(value.put())),"input Value pattern");
        std::string url=fixture.url();std::wstring target(url.begin(),url.end());auto target_bstr=SysAllocString(target.c_str());auto set_result=value->SetValue(target_bstr);SysFreeString(target_bstr);check(set_result,"set target");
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
        invoke_hwnd(child(hwnd,110));
        if(!until([&]{
            Ptr<IUIAutomationElement> page;automation->ElementFromHandle(hwnd,page.put());if(!page.p)return false;
            VARIANT v;VariantInit(&v);v.vt=VT_BSTR;v.bstrVal=SysAllocString(L"Проверка сайта · completed");Ptr<IUIAutomationCondition> condition;
            automation->CreatePropertyCondition(UIA_NamePropertyId,v,condition.put());VariantClear(&v);Ptr<IUIAutomationElement> result;
            page->FindFirst(TreeScope_Descendants,condition.p,result.put());return result.p!=nullptr;
        },20))throw std::runtime_error("GUI diagnostic did not complete");
        snapshot(hwnd,evidence/L"05-completed.png");
        PostMessageW(hwnd,WM_CLOSE,0,0);
        if(WaitForSingleObject(process.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("App did not exit");
        DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);if(exit!=0)throw std::runtime_error("App exit was not clean");
        CloseHandle(process.hProcess);process.hProcess=nullptr;
        if(!std::filesystem::exists(data/L"contour.sqlite3"))throw std::runtime_error("GUI result database missing");
        std::ofstream receipt(evidence/L"ui-entry-point.txt");receipt<<"PASS: Contour.exe launch, four real tabs via UI Automation Invoke, input via Value, explicit ownership Toggle, loopback HTTP diagnostic, completed GUI task, clean exit, SQLite database present.\n";
        std::cout<<"PASS GUI entry point and UI Automation; PNGs in evidence directory\n";CoUninitialize();return 0;
    }catch(const std::exception& e) {
        if(hwnd)PostMessageW(hwnd,WM_CLOSE,0,0);
        if(process.hProcess){if(WaitForSingleObject(process.hProcess,5000)!=WAIT_OBJECT_0)TerminateProcess(process.hProcess,3);CloseHandle(process.hProcess);}
        std::cerr<<"FAIL UI "<<e.what()<<"\n";return 1;
    }
}
