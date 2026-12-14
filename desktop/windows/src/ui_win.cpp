#include "contour/ui.hpp"
#include "contour/platform.hpp"
#include "contour/store.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <ole2.h>
#include <uiautomation.h>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>
namespace contour {
namespace {
constexpr UINT progress_message=WM_APP+10,done_message=WM_APP+11,tray_message=WM_APP+12;
constexpr int target_id=10,code_id=11,marker_id=12,extra_id=13,consent_id=14;
ID2D1Factory* factory=nullptr;
IDWriteFactory* writer=nullptr;
template<class T>void release(T*& p){if(p){p->Release();p=nullptr;}}
D2D1_COLOR_F color(unsigned rgb){return D2D1::ColorF(rgb);}
struct Palette {unsigned bg=0x0e1821,panel=0x192b37,border=0x35505e,text=0xe8f2f6,muted=0xb6cbd5,accent=0x9be6d6,accentText=0x12343d,selected=0x264b4e;};
struct Skin {
    ID2D1HwndRenderTarget* target=nullptr;
    ID2D1SolidColorBrush* brush=nullptr;
    IDWriteTextFormat* format=nullptr;
    Palette palette;
    float font=15,zoom=1;
    bool bold=false,button=false,card=false,draw_text=true;
    ~Skin(){release(brush);release(target);release(format);}
    void paint(HWND hwnd) {
        PAINTSTRUCT ps;BeginPaint(hwnd,&ps);RECT rc{};GetClientRect(hwnd,&rc);
        auto dpi=static_cast<float>(GetDpiForWindow(hwnd))*zoom;
        if(!target && rc.right>0&&rc.bottom>0) {
            auto properties=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,D2D1::PixelFormat(),dpi,dpi);
            auto result=factory->CreateHwndRenderTarget(properties,D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(static_cast<UINT>(rc.right),static_cast<UINT>(rc.bottom))),&target);
            if(FAILED(result)){properties.type=D2D1_RENDER_TARGET_TYPE_SOFTWARE;factory->CreateHwndRenderTarget(properties,D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(static_cast<UINT>(rc.right),static_cast<UINT>(rc.bottom))),&target);}
            if(target)target->CreateSolidColorBrush(color(palette.text),&brush);
        }
        if(target&&brush) {
            target->BeginDraw();target->Clear(color(palette.bg));
            auto size=target->GetSize();auto bounds=D2D1::RectF(1,1,size.width-1,size.height-1);
            if(button||card) {
                brush->SetColor(color(button?palette.selected:palette.panel));
                target->FillRoundedRectangle(D2D1::RoundedRect(bounds,button?8.0f:12.0f,button?8.0f:12.0f),brush);
                brush->SetColor(color(GetFocus()==hwnd?palette.accent:palette.border));
                target->DrawRoundedRectangle(D2D1::RoundedRect(bounds,button?8.0f:12.0f,button?8.0f:12.0f),brush,GetFocus()==hwnd?2.0f:1.0f);
            }
            if(draw_text) {
                if(!format) {
                    writer->CreateTextFormat(L"Segoe UI",nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,font,L"ru-RU",&format);
                    if(format){format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);format->SetParagraphAlignment(button?DWRITE_PARAGRAPH_ALIGNMENT_CENTER:DWRITE_PARAGRAPH_ALIGNMENT_NEAR);format->SetTextAlignment(button?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);}
                }
                int n=GetWindowTextLengthW(hwnd);std::wstring text(static_cast<std::size_t>(n)+1,0);GetWindowTextW(hwnd,text.data(),n+1);
                brush->SetColor(color(IsWindowEnabled(hwnd)?palette.text:palette.muted));
                if(format)target->DrawText(text.data(),static_cast<UINT32>(n),format,D2D1::RectF(button?8.0f:0,button?2.0f:0,size.width-(button?8.0f:0),size.height),brush);
            }
            auto result=target->EndDraw();
            if(result==D2DERR_RECREATE_TARGET){release(brush);release(target);InvalidateRect(hwnd,nullptr,FALSE);}
        }
        EndPaint(hwnd,&ps);
    }
};
LRESULT CALLBACK skin_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto* s=reinterpret_cast<Skin*>(data);
    switch(msg) {
    case WM_PAINT:s->paint(hwnd);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_SIZE:if(s->target)s->target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));InvalidateRect(hwnd,nullptr,FALSE);break;
    case WM_SETFOCUS:if(s->button)automation_focus(hwnd);[[fallthrough]];
    case WM_KILLFOCUS:case WM_ENABLE:InvalidateRect(hwnd,nullptr,FALSE);break;
    case WM_GETOBJECT:if(s->button&&static_cast<LONG>(lp)==UiaRootObjectId)return automation_object(hwnd,wp,lp);break;
    case WM_NCDESTROY:{auto result=DefSubclassProc(hwnd,msg,wp,lp);RemoveWindowSubclass(hwnd,skin_proc,1);delete s;return result;}
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
struct RootState {std::string page,filter="Все",group;std::vector<std::string> back;std::map<std::string,std::map<int,std::string>> inputs;int report_line=0;int scroll=0;std::int64_t selected=0;bool consent=false;};
struct App {
    HINSTANCE instance{};
    HWND hwnd{},viewport{},input{};
    HFONT input_font{};
    Palette palette;
    std::filesystem::path directory;
    std::unique_ptr<Store> store;
    std::string storage_error,theme="dark";
    double zoom=1;
    int root=0,next_id=500,content_height=0;
    bool rebuilding=false,running=false,exiting=false;
    std::array<RootState,4> roots;
    std::vector<HWND> widgets;
    std::map<int,std::function<void()>> actions;
    std::vector<Report> history;
    std::mutex live_mutex;
    Report live;
    std::jthread worker;
    std::atomic<bool> done=false;
    std::string preview_text;
    Skin background,viewport_background;
    App(HINSTANCE h,std::filesystem::path d):instance(h),directory(std::move(d)) {
        open_store();
        if(store){history=store->reports();theme=store->get("theme","dark");try{zoom=std::stod(store->get("zoom","1"));}catch(...){zoom=1;}}
        zoom=std::clamp(zoom,0.85,1.15);
    }
    void open_store() {
        store.reset();storage_error.clear();
        try{store=std::make_unique<Store>(directory);}
        catch(const std::exception& e) {
            storage_error=e.what();
            try{store=std::make_unique<Store>(directory,true);}catch(...){}
        }
    }
    ~App(){if(worker.joinable()){worker.request_stop();worker.join();}if(input_font)DeleteObject(input_font);}
    RootState& state(){return roots[static_cast<std::size_t>(root)];}
    std::map<int,std::string>& values(){return state().inputs[state().page];}
    float factor()const{return static_cast<float>(GetDpiForWindow(hwnd))/96.0f*static_cast<float>(zoom);}
    int px(float dip)const{return static_cast<int>(dip*factor()+0.5f);}
    void colors() {
        palette={};bool light=theme=="light";
        if(theme=="system"){DWORD value=0,size=sizeof(value);if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS)light=value!=0;}
        if(light)palette={0xf4f8fa,0xffffff,0x657e8a,0x142d3c,0x415c69,0x176b64,0xffffff,0xd8efeb};
        HIGHCONTRASTW contrast{sizeof(contrast),0,nullptr};
        if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0)&&(contrast.dwFlags&HCF_HIGHCONTRASTON)) {
            auto rgb=[](COLORREF c){return (static_cast<unsigned>(GetRValue(c))<<16)|(static_cast<unsigned>(GetGValue(c))<<8)|GetBValue(c);};
            palette.bg=palette.panel=rgb(GetSysColor(COLOR_WINDOW));palette.text=palette.muted=rgb(GetSysColor(COLOR_WINDOWTEXT));
            palette.selected=rgb(GetSysColor(COLOR_HIGHLIGHT));palette.accent=palette.border=rgb(GetSysColor(COLOR_HIGHLIGHTTEXT));
        }
        background.palette=palette;background.draw_text=false;background.zoom=static_cast<float>(zoom);
        release(background.brush);release(background.target);viewport_background.palette=palette;viewport_background.draw_text=false;viewport_background.zoom=static_cast<float>(zoom);release(viewport_background.brush);release(viewport_background.target);if(viewport)InvalidateRect(viewport,nullptr,FALSE);
        BOOL dark=light?FALSE:TRUE;DwmSetWindowAttribute(hwnd,20,&dark,sizeof(dark));
    }
    void capture() {
        if(rebuilding||!viewport)return;
        for(int id:{target_id,code_id,marker_id,extra_id})if(auto edit=GetDlgItem(viewport,id)) {
            int n=GetWindowTextLengthW(edit);std::wstring value(static_cast<std::size_t>(n)+1,0);GetWindowTextW(edit,value.data(),n+1);value.resize(n);
            values()[id]=utf8(value);
        }
        if(auto report=GetDlgItem(viewport,400))state().report_line=static_cast<int>(SendMessageW(report,EM_GETFIRSTVISIBLELINE,0,0));
        if(auto c=GetDlgItem(viewport,consent_id))state().consent=SendMessageW(c,BM_GETCHECK,0,0)==BST_CHECKED;
    }
    std::string value(int id){capture();return values()[id];}
    HWND widget(const wchar_t* type,const std::string& text,int id,float x,float y,float w,float h,DWORD style=0,HWND parent=nullptr) {
        if(!parent)parent=viewport;
        auto window=CreateWindowExW(0,type,wide(text).c_str(),WS_CHILD|WS_VISIBLE|style,px(x),px(y-(parent==viewport?state().scroll:0)),px(w),px(h),parent,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        if(!window)throw std::runtime_error("Cannot create Windows control");
        widgets.push_back(window);return window;
    }
    void skin(HWND control,float font,bool bold,bool button,bool card,unsigned bg,unsigned text) {
        auto* s=new Skin;s->palette=palette;s->palette.bg=bg;s->palette.text=text;s->font=font;s->bold=bold;s->button=button;s->card=card;s->zoom=static_cast<float>(zoom);
        SetWindowSubclass(control,skin_proc,1,reinterpret_cast<DWORD_PTR>(s));
    }
    void label(const std::string& text,float x,float y,float w,float h,float size=15,bool bold=false,bool panel=false,unsigned tint=0) {
        auto c=widget(L"STATIC",text,next_id++,x,y,w,h);
        skin(c,size,bold,false,false,panel?palette.panel:palette.bg,tint?tint:palette.text);
    }
    void panel(float x,float y,float w,float h) {
        auto c=widget(L"STATIC","",next_id++,x,y,w,h);skin(c,15,false,false,true,palette.bg,palette.text);
    }
    void button(const std::string& text,float x,float y,float w,float h,std::function<void()> action,bool primary=false,HWND parent=nullptr,int fixed_id=0) {
        int id=fixed_id?fixed_id:next_id++;auto c=widget(L"BUTTON",text,id,x,y,w,h,WS_TABSTOP|BS_PUSHBUTTON,parent);
        auto pal=palette;if(primary){pal.selected=palette.accent;pal.text=palette.accentText;}
        auto* s=new Skin;s->palette=pal;s->font=15;s->bold=primary;s->button=true;s->zoom=static_cast<float>(zoom);
        SetWindowSubclass(c,skin_proc,1,reinterpret_cast<DWORD_PTR>(s));actions[id]=std::move(action);
    }
    HWND edit(int id,const std::string& hint,float x,float y,float w,float h,bool multi=false,const std::string& preset={}) {
        if(!values().contains(id))values()[id]=preset;
        auto c=widget(L"EDIT",values()[id],id,x,y,w,h,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|(multi?ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL:0));
        SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,multi?65536:4096,0);
        SendMessageW(c,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(wide(hint).c_str()));if(id==target_id)input=c;return c;
    }
    void report_box(const std::string& text,float x,float y,float w,float h) {
        auto c=widget(L"EDIT",text,400,x,y,w,h,WS_TABSTOP|WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL);
        SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_LINESCROLL,0,state().report_line);
    }
    void push(std::string page) {capture();if(page=="probe"){auto target=values()[target_id];if(target.starts_with("http://")||target.starts_with("https://"))state().inputs[page][target_id]=target;}state().back.push_back(state().page);state().page=std::move(page);state().scroll=0;build();}
    void back(){capture();if(!state().back.empty()){state().page=state().back.back();state().back.pop_back();}else state().page.clear();state().scroll=0;build();}
    void navigate(int tab){capture();root=tab;build();}
    Report snapshot(){std::lock_guard lock(live_mutex);return live;}
    void persist(Report& r) {
        if(store&&!store->readonly())try{store->save(r);}catch(const std::exception& e){storage_error=e.what();}
        if(!r.id)r.id=history.empty()?1:history.front().id+1;
        auto p=std::find_if(history.begin(),history.end(),[&](const auto& h){return h.id==r.id;});
        if(p==history.end())history.insert(history.begin(),r);else *p=r;
    }
    void start(bool local) {
        capture();
        if(running){MessageBoxW(hwnd,L"Дождитесь текущей задачи или остановите её.",L"Контур",MB_OK);return;}
        ProbeOptions options;
        if(!local) {
            if(!state().consent){MessageBoxW(hwnd,L"Подтвердите, что цель принадлежит вам или разрешена владельцем.",L"Подтверждение цели",MB_ICONINFORMATION);return;}
            options.target=Url::parse(values()[target_id]);options.rule=SiteRule::parse(values()[code_id],values()[marker_id]);
        }
        if(worker.joinable())worker.join();
        Report initial;initial.title=local?"Локальная диагностика":"Проверка сайта";initial.target=local?"local://adapters":redact_url(options.target.string());
        initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;}
        running=true;done=false;const auto id=initial.id;
        worker=std::jthread([this,local,options,id](std::stop_token stop) {
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=local?diagnose_local(stop,update):diagnose(options,stop,update);result.id=id;
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });
        root=2;state().selected=id;state().page.clear();build();tray();
    }
    void finish() {
        if(!running||!done)return;
        if(worker.joinable())worker.join();
        auto r=snapshot();persist(r);running=false;tray();build();
    }
    void cancel(){if(running)worker.request_stop();}
    void show_report(std::int64_t id){state().selected=id;push("report");}
    std::optional<Report> selected_report() {
        if(running){auto s=snapshot();if(s.id==state().selected)return s;}
        auto it=std::find_if(history.begin(),history.end(),[&](const auto& r){return r.id==state().selected;});
        if(it!=history.end())return *it;return {};
    }
    std::filesystem::path file_dialog(bool save,const wchar_t* filter,const wchar_t* extension) {
        std::vector<wchar_t> file(32768);OPENFILENAMEW ofn{sizeof(ofn)};ofn.hwndOwner=hwnd;ofn.lpstrFilter=filter;ofn.lpstrFile=file.data();ofn.nMaxFile=static_cast<DWORD>(file.size());
        ofn.lpstrDefExt=extension;ofn.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        if(save?GetSaveFileNameW(&ofn):GetOpenFileNameW(&ofn))return file.data();return {};
    }
    void export_html() {
        auto report=selected_report();if(!report)return;
        auto path=file_dialog(true,L"HTML report\0*.html\0\0",L"html");if(path.empty())return;
        auto temporary=path;temporary+=L".contour.tmp";
        if(std::filesystem::exists(temporary))throw std::runtime_error("Temporary export path already exists");
        {std::ofstream f(temporary,std::ios::binary);auto bytes=report_html(*report);f.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));if(!f)throw std::runtime_error("Export write failed");}
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){std::filesystem::remove(temporary);throw std::runtime_error("Cannot publish export");}
        MessageBoxW(hwnd,L"HTML сохранён. Секреты, путь URL и локальные адреса скрыты. Отчёт не содержит активного кода.",L"Экспорт",MB_OK);
    }
    void choose_directory() {
        if(running)throw std::runtime_error("Stop the active task before changing the data directory");
        IFileOpenDialog* dialog=nullptr;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))throw std::runtime_error("Folder dialog unavailable");
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
        if(SUCCEEDED(dialog->Show(hwnd))) {
            IShellItem* item=nullptr;
            if(SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path=nullptr;
                if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) {directory=path;CoTaskMemFree(path);open_store();if(store)history=store->reports();}
                item->Release();
            }
        }
        dialog->Release();build();
    }
    void backup() {
        if(!store)throw std::runtime_error("Choose a writable data directory first");
        auto path=file_dialog(true,L"SQLite snapshot\0*.sqlite3\0\0",L"sqlite3");if(path.empty())return;
        if(MessageBoxW(hwnd,L"Копия содержит проекты, историю и локальные сетевые адреса. Пароли и тела HTTP не сохраняются. Создать копию?",L"Состав резервной копии",MB_YESNO|MB_ICONINFORMATION)!=IDYES)return;
        store->backup(path);MessageBoxW(hwnd,L"Транзакционная копия базы создана.",L"Контур",MB_OK);
    }
    void import_preview() {
        auto path=file_dialog(false,L"Android backup v14\0*.json\0\0",L"json");if(path.empty())return;
        if(std::filesystem::file_size(path)>64u*1024u*1024u)throw std::runtime_error("Backup limit: 64 MiB");
        std::ifstream input_file(path,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(input_file)),{});
        const auto preview=preview_android_backup(bytes);std::ostringstream s;s<<"Android v"<<preview.schema<<"\r\n";
        for(auto& [name,count]:preview.sections)s<<name<<": "<<count<<"\r\n";
        for(auto& warning:preview.warnings)s<<"\r\n"<<warning;
        s<<"\r\nТранзакционное восстановление Android пока недоступно. Ничего не импортировано и не запущено.";
        preview_text=s.str();push("import");
    }
    void input_open() {
        auto text=value(target_id);
        if(text.find("://")!=std::string::npos) {
            if(text.starts_with("http://")||text.starts_with("https://")){(void)Url::parse(text);push("probe");}
            else {preview_text="Распознана ссылка профиля. Импорт и запуск этого формата ещё недоступны. Ссылка и её секреты не сохранены.";push("import");}
        }else {
            if(text.find(':')!=std::string::npos)(void)Subnet6::parse(text);else (void)Subnet4::parse(text);
            capture();root=1;state().inputs["tool:subnets"][target_id]=text;push("tool:subnets");
        }
    }
    void calculate_subnet() {
        auto text=value(target_id);Report r;r.title="Калькулятор подсетей";r.target="local://subnet";r.started=utc_now();r.finished=r.started;r.state=TaskState::completed;r.result="calculated";
        std::ostringstream s;
        if(text.find(':')!=std::string::npos) {
            auto n=Subnet6::parse(text);s<<"Network: "<<Subnet6::text(n.network)<<"/"<<n.prefix<<"\r\nLast: "<<Subnet6::text(n.last)<<"\r\nAddresses: "<<n.count();
        }else {
            auto n=Subnet4::parse(text);s<<"Network: "<<n.cidr()<<"\r\nMask: "<<Subnet4::text(n.mask())<<"\r\nBroadcast: "<<Subnet4::text(n.broadcast())
                <<"\r\nFirst: "<<Subnet4::text(n.first())<<"\r\nLast: "<<Subnet4::text(n.last())<<"\r\nUsable: "<<n.usable();
            std::vector<std::pair<std::string,int>> needs;std::istringstream lines(values()[extra_id]);std::string line;
            while(std::getline(lines,line,';')){if(trim(line).empty())continue;auto equal=line.find('=');if(equal==std::string::npos)throw std::invalid_argument("VLSM format: name=20;other=8");
                std::size_t consumed=0;int count=std::stoi(trim(line.substr(equal+1)),&consumed);if(consumed!=trim(line.substr(equal+1)).size())throw std::invalid_argument("Invalid VLSM count");needs.emplace_back(trim(line.substr(0,equal)),count);}
            for(auto& a:vlsm(n,needs))s<<"\r\n"<<a.name<<": "<<(a.network?a.network->cidr():"does not fit");
        }
        r.facts.push_back({"Subnet","calculated",s.str(),0});persist(r);show_report(r.id);
    }
    void calculate_dish() {
        auto number=[&](int id){auto v=value(id);std::replace(v.begin(),v.end(),',','.');std::size_t n=0;double x=std::stod(v,&n);if(n!=v.size())throw std::invalid_argument("Invalid coordinate");return x;};
        auto a=dish_angles(number(target_id),number(code_id),number(marker_id));Report r;r.title="Спутниковая антенна";r.target="local://dish";r.started=utc_now();r.finished=r.started;r.state=TaskState::completed;r.result="calculated";
        auto display=[](std::optional<double> v){return v?std::to_string(*v):"undefined";};
        r.facts.push_back({"WGS84","calculated","Azimuth: "+display(a.azimuth)+" deg\r\nElevation: "+std::to_string(a.elevation)+" deg\r\nSkew: "+display(a.skew)+" deg\r\nRange: "+std::to_string(a.range_km)+" km\r\n"+(a.elevation<0?"Below horizon; no reception expected":"Geometric calculation; no RF signal measured"),0});
        persist(r);show_report(r.id);
    }
    float overview(float w) {
        const bool narrow=w<850;const float side=narrow?w:(w-16)*0.65f;
        panel(0,8,side,140);label("МАРШРУТИЗАЦИЯ",20,24,side-40,22,14,true,true,palette.accent);
        label("Напрямую",20,48,side-40,38,28,true,true);label("Системный туннель выключен",20,91,side-40,22,15,false,true);
        button("Настроить",20,118,150,32,[&]{root=1;push("tool:keys");},true);
        float y=164;
        if(!narrow) {
            panel(side+16,8,w-side-16,66);label("ПОДКЛЮЧЕНИЕ",side+30,18,w-side-42,20,14,true,true,palette.accent);
            label("Не измерено",side+30,43,w-side-42,25,17,true,true);
            panel(side+16,82,w-side-16,66);label("ЗАДАЧИ",side+30,92,w-side-42,20,14,true,true,0xbcc8ff);
            label(running?"Выполняется 1 задача":"Нет активных задач",side+30,117,w-side-42,25,17,true,true);
        }
        label("Быстрый запуск",0,y,w,24,15,true);y+=30;
        edit(target_id,"Сайт, IP, сеть или ссылка",0,y,w-140,42);
        button("Открыть",w-128,y,128,42,[&]{input_open();},true);y+=58;
        label("Что проверим?",0,y,w,30,20,true);y+=38;
        const std::array<std::pair<std::string,std::string>,4> cards={{{"Проверить сайт","audit"},{"Моя сеть","devices"},{"Найти блокировку","blocking"},{"Смотреть ТВ","channels"}}};
        float cardw=(w-(narrow?12:36))/(narrow?2:4);
        for(std::size_t i=0;i<cards.size();++i) {
            auto col=narrow?i%2:i;auto row=narrow?i/2:0;auto title=cards[i].first;auto id=cards[i].second;
            button(title,static_cast<float>(col)*(cardw+12),y+static_cast<float>(row)*70,cardw,58,[this,id]{capture();root=1;push("tool:"+id);});
        }
        y+=narrow?140:70;
        button("Локальная диагностика",0,y,260,40,[&]{start(true);});
        label("Данные локальны. Проверка запускается по вашему действию.",0,y+52,w,44,14,false,false,palette.muted);
        return y+106;
    }
    float tool_catalog(float w) {
        edit(target_id,"Найти инструмент: сайт, DNS, камера…",0,8,w,42);
        button("Найти",w-120,60,120,36,[&]{capture();build();});
        const std::vector<std::string> filters={"Все","Анализ","Сеть","Защита и доступ","ТВ"};float x=0;
        for(auto filter:filters){float width=filter=="Защита и доступ"?172.0f:filter=="Анализ"?100.0f:76.0f;button(filter,x,108,width,36,[this,filter]{capture();state().filter=filter;build();},state().filter==filter);x+=width+8;}
        float y=164;auto query=values()[target_id];auto fold=[](std::string s){auto ws=wide(s);if(!ws.empty())CharLowerBuffW(ws.data(),static_cast<DWORD>(ws.size()));return utf8(ws);};
        auto q=fold(query);bool any=false;std::size_t group_index=0;
        for(const auto& group:{"Сайты и SEO","IP и подсети","Моя сеть","Защита и доступ","Телевидение"}) {
            std::vector<const Tool*> matches;
            for(auto& t:tools())if(t.group==group&&(state().filter=="Все"||t.category==state().filter)&&(q.empty()||fold(t.title+" "+t.group+" "+t.reason).find(q)!=std::string::npos))matches.push_back(&t);
            if(matches.empty())continue;any=true;
            if(q.empty()) {
                const bool columns=w>=850;const float cardw=columns?(w-16)/2:w;
                const float gx=columns&&group_index%2?cardw+16:0;const float gy=164+static_cast<float>(columns?group_index/2:group_index)*100;
                button(group,gx,gy,cardw,88,[this,group]{state().group=group;push("group");});
                label(std::to_string(matches.size())+" инструментов · статусы внутри",gx+16,gy+58,cardw-32,22,14,false,true,palette.muted);++group_index;
                y=gy+100;
            }else for(auto* t:matches){auto id=t->id;button(t->title+" · "+t->state,0,y,w,52,[this,id]{push("tool:"+id);});y+=62;}
        }
        if(!any){label("По этому запросу инструментов нет.",0,y,w,48);y+=64;}
        return y+8;
    }
    float tool_group(float w) {
        float y=8;label(state().group,0,y,w,32,22,true);y+=44;
        for(auto& t:tools())if(t.group==state().group) {
            auto id=t.id;button(t.title+" · "+t.state,0,y,w,48,[this,id]{push("tool:"+id);});y+=52;
            label(t.reason,12,y,w-24,44,14,false,false,palette.muted);y+=50;
        }
        return y;
    }
    float probe_form(float w) {
        label("Предпросмотр проверки",0,8,w,32,22,true);
        label("Прямой маршрут. Windows DNS. До 5 перенаправлений того же origin; тело ≤2 МиБ.",0,48,w,48,15,false,false,palette.muted);
        edit(target_id,"https://ваш-сайт/",0,104,w,42);
        label("Ожидаемый код 2xx (необязательно)",0,160,w,24);
        edit(code_id,"200",0,190,180,40);
        label("Буквальная метка тела (необязательно)",0,244,w,24);
        edit(marker_id,"До 160 UTF-8 байт",0,274,w,40);
        auto consent=widget(L"BUTTON","Цель моя или проверка разрешена владельцем",consent_id,0,330,w,42,BS_AUTOCHECKBOX|WS_TABSTOP);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        SendMessageW(consent,BM_SETCHECK,state().consent?BST_CHECKED:BST_UNCHECKED,0);
        button("Начать проверку",0,386,240,44,[&]{start(false);},true,nullptr,110);
        label("403 и 429 — факты ответа. Они не доказывают блокировку или работу входа, чатов и звонков.",0,444,w,60,14,false,false,palette.muted);
        return 516;
    }
    float tool_view(float w,const std::string& id) {
        auto it=std::find_if(tools().begin(),tools().end(),[&](const auto& t){return t.id==id;});
        if(it==tools().end())throw std::runtime_error("Unknown tool");
        label(it->title,0,8,w,36,24,true);label(it->reason,0,56,w,58,15,false,false,palette.muted);
        if(id=="audit"||id=="blocking") {button("Открыть проверку",0,128,250,44,[&]{push("probe");},true);return 216;}
        if(id=="devices"||id=="myip"||id=="wifi") {button("Снять локальные показания",0,128,320,44,[&]{start(true);},true);label("Пассивное чтение IP Helper / WLAN. LAN-сканирование и внешние запросы не выполняются.",0,190,w,70);return 276;}
        if(id=="subnets") {
            edit(target_id,"192.0.2.5/24 или 2001:db8::1/64",0,130,w,44);
            label("VLSM (IPv4, необязательно): имя=20;другое=8",0,190,w,32);
            edit(extra_id,"Офис=20;Лаборатория=8",0,230,w,44);
            button("Рассчитать",0,294,220,44,[&]{calculate_subnet();},true);return 370;
        }
        if(id=="satellite") {
            label("Широта · долгота · орбитальная позиция, градусы",0,130,w,32);
            edit(target_id,"Широта −90…90",0,174,w,42);edit(code_id,"Долгота −180…180",0,232,w,42);edit(marker_id,"Спутник −180…180",0,290,w,42);
            button("Рассчитать",0,352,220,44,[&]{calculate_dish();},true);return 428;
        }
        panel(0,132,w,136);label("Недоступно в этой сборке",20,150,w-40,32,20,true,true);
        label("Функция не запускает внешние программы и не меняет сеть. Причина: "+it->reason,20,192,w-40,64,15,false,true);
        return 290;
    }
    float task_list(float w) {
        float x=0;for(auto filter:{"Все","В работе","Завершены","С ошибкой"}){std::string f=filter;button(f,x,8,144,36,[this,f]{state().filter=f;build();},state().filter==f);x+=152;}
        float y=64;bool any=false;const bool wide=w>=850;const float list_width=wide?(w-20)*0.56f:w;
        if(wide) {
            auto selected=selected_report();float dx=list_width+20;float dw=w-dx;panel(dx,64,dw,300);
            label(selected?selected->title:"Детали задачи",dx+20,84,dw-40,56,20,true,true);
            label(selected?(task_state_name(selected->state)+" · "+selected->result):"Выберите задачу в списке",dx+20,152,dw-40,70,15,false,true,palette.muted);
            if(selected){auto id=selected->id;button("Смотреть отчёт",dx+20,252,dw-40,44,[this,id]{show_report(id);},true);}
            if(running)button("Остановить",dx+20,310,dw-40,36,[&]{cancel();});
        }
        auto display=history;if(running){auto s=snapshot();for(auto& r:display)if(r.id==s.id)r=s;}
        for(auto& r:display) {
            if(state().filter=="В работе"&&r.state!=TaskState::running)continue;
            if(state().filter=="Завершены"&&r.state!=TaskState::completed)continue;
            if(state().filter=="С ошибкой"&&!(r.state==TaskState::failed||r.state==TaskState::interrupted||(r.state==TaskState::completed&&r.result!="success"&&r.result!="calculated"&&r.result!="passive_snapshot")))continue;
            any=true;auto id=r.id;button(r.title+" · "+task_state_name(r.state),0,y,list_width,50,[this,id,wide]{if(wide){state().selected=id;build();}else show_report(id);});
            label(r.state==TaskState::running?"Выполнено этапов: "+std::to_string(r.facts.size()):r.result,12,y+56,list_width-24,30,14,false,false,palette.muted);y+=100;
        }
        if(!any){label("Задач пока нет. Начните локальную диагностику или проверку своего сайта.",0,y,w,72);y+=88;}
        if(running){button("Остановить",0,y,200,42,[&]{cancel();});y+=60;}
        return wide?std::max(y,384.0f):y;
    }
    float report_view(float w,float available) {
        auto report=selected_report();if(!report){label("Отчёт не найден.",0,8,w,48);return 80;}
        label(report->title+" · "+task_state_name(report->state),0,8,w,38,22,true);
        auto height=std::max(200.0f,available-126);
        report_box(report_text(*report),0,58,w,height);
        if(report->state==TaskState::running)button("Остановить",0,70+height,180,42,[&]{cancel();});
        else button("Экспорт HTML",0,70+height,200,42,[&]{export_html();});
        return 126+height;
    }
    float data_view(float w) {
        float x=0;for(auto filter:{"Проекты","История","Отчёты","Хранилище"}){std::string f=filter;button(f,x,8,144,36,[this,f]{state().filter=f;build();},state().filter==f);x+=152;}
        float y=64;
        if(state().filter=="Все"||state().filter=="Проекты") {
            label("Мои проекты",0,y,w,32,22,true);y+=44;
            if(store)for(auto& [id,name]:store->projects()){label(name+(state().selected==id?" · выбран":""),12,y,w-24,30);auto chosen=id;button("Выбрать проект "+name,0,y+36,w,40,[this,chosen]{state().selected=chosen;build();});y+=90;}
            button("Новый проект",0,y,210,42,[&]{push("newproject");},true);y+=62;
        }else if(state().filter=="История"||state().filter=="Отчёты") {
            if(history.empty()){label("Сохранённых отчётов нет.",0,y,w,60);y+=76;}
            for(auto& r:history){auto id=r.id;button(r.title+" · "+r.started,0,y,w,48,[this,id]{show_report(id);});y+=60;}
        }else {
            std::uintmax_t bytes=0;std::size_t count=0;std::error_code error;
            for(std::filesystem::recursive_directory_iterator i(directory,std::filesystem::directory_options::skip_permission_denied,error),end;i!=end&&!error;i.increment(error))if(i->is_regular_file(error)){bytes+=i->file_size(error);++count;}
            label("Хранилище: "+std::to_string(bytes)+" байт · "+std::to_string(count)+" файлов",0,y,w,52,22,true);y+=66;
            label("Данные: "+utf8(directory.wstring())+"\r\nЗаписи и медиа в этой сборке не создаются.",0,y,w,76);y+=96;
        }
        button("Резервная копия",0,y,230,42,[&]{backup();});y+=54;
        button("Предпросмотр Android v14",0,y,310,42,[&]{import_preview();});y+=54;
        button("Выбрать каталог данных",0,y,310,42,[&]{choose_directory();});y+=64;
        label(storage_error.empty()?"Проекты и история хранятся локально.":("Режим просмотра / сохранение недоступно: "+storage_error),0,y,w,80,14,false,false,palette.muted);
        return y+96;
    }
    void settings() {
        auto menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,1,L"Тёмная тема");AppendMenuW(menu,MF_STRING,2,L"Светлая тема");AppendMenuW(menu,MF_STRING,3,L"Как в системе");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,4,L"Масштаб 85%");AppendMenuW(menu,MF_STRING,5,L"Масштаб 100%");AppendMenuW(menu,MF_STRING,6,L"Масштаб 115%");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,7,L"Компактное окно");AppendMenuW(menu,MF_STRING,8,L"Обычное окно");
        POINT pos;GetCursorPos(&pos);int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pos.x,pos.y,0,hwnd,nullptr);DestroyMenu(menu);
        if(choice>=1&&choice<=3)theme=choice==1?"dark":choice==2?"light":"system";
        if(choice>=4&&choice<=6)zoom=choice==4?0.85:choice==5?1:1.15;
        if(store){store->set("theme",theme);store->set("zoom",std::to_string(zoom));}
        if(choice==7||choice==8) {
            MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);auto wa=mi.rcWork;
            int width=static_cast<int>((wa.right-wa.left)*(choice==7?0.6:0.8)),height=static_cast<int>((wa.bottom-wa.top)*0.75);
            SetWindowPos(hwnd,nullptr,wa.left+(wa.right-wa.left-width)/2,wa.top+(wa.bottom-wa.top-height)/2,width,height,SWP_NOZORDER);
        }
        colors();build();
    }
    void build() {
        if(!hwnd||!viewport||rebuilding)return;
        capture();rebuilding=true;int focused_id=GetFocus()?GetDlgCtrlID(GetFocus()):0;input=nullptr;
        for(auto c:widgets)DestroyWindow(c);widgets.clear();actions.clear();next_id=500;
        if(input_font)DeleteObject(input_font);
        input_font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        RECT rc;GetClientRect(hwnd,&rc);float w=rc.right/factor(),h=rc.bottom/factor();float contentw=w-48;
        MoveWindow(viewport,px(24),px(72),px(contentw),std::max(1,px(h-140)),TRUE);
        auto heading=widget(L"STATIC",std::array<std::string,4>{"Обзор","Инструменты","Задачи","Данные"}[root],next_id++,24,18,w-240,44,0,hwnd);
        skin(heading,28,true,false,false,palette.bg,palette.text);
        button("Настройки",w-190,20,166,38,[&]{settings();},false,hwnd,190);
        for(int tab=0;tab<4;++tab) {
            const auto title=std::array<std::string,4>{"Обзор","Инструменты","Задачи","Данные"}[tab];
            button(title,24+tab*(w-48)/4,h-55,(w-60)/4,40,[this,tab]{navigate(tab);},tab==root,hwnd,100+tab);
        }
        float offset=0;auto page=state().page;
        if(!page.empty()){button("Назад",0,0,128,36,[&]{back();});offset=52;}
        // Put detail controls in a common translated content area without losing the viewport clip.
        const auto before=widgets.size();
        float end=0;
        if(page=="report")end=report_view(contentw,h-140-offset);
        else if(page=="probe")end=probe_form(contentw);
        else if(page=="import"){label("Предпросмотр импорта",0,8,contentw,36,22,true);report_box(preview_text,0,58,contentw,300);end=380;}
        else if(page=="newproject") {
            label("Новый проект",0,8,contentw,36,22,true);edit(extra_id,"Название проекта",0,60,contentw,42);
            button("Создать проект",0,120,230,44,[&]{if(!store)throw std::runtime_error("Choose a writable data directory");state().selected=store->add_project(value(extra_id));values()[extra_id].clear();back();},true);end=190;
        }else if(page=="group")end=tool_group(contentw);
        else if(page.starts_with("tool:"))end=tool_view(contentw,page.substr(5));
        else if(root==0)end=overview(contentw);
        else if(root==1)end=tool_catalog(contentw);
        else if(root==2)end=task_list(contentw);
        else end=data_view(contentw);
        if(offset)for(std::size_t i=before;i<widgets.size();++i)if(GetParent(widgets[i])==viewport) {
            RECT control;GetWindowRect(widgets[i],&control);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&control),2);
            SetWindowPos(widgets[i],nullptr,control.left,control.top+px(offset),0,0,SWP_NOSIZE|SWP_NOZORDER);
        }
        content_height=static_cast<int>(end+offset);
        SCROLLINFO scroll{sizeof(scroll),SIF_RANGE|SIF_PAGE|SIF_POS,0,std::max(0,content_height),static_cast<UINT>(std::max(1.0f,h-140)),state().scroll,0};
        SetScrollInfo(hwnd,SB_VERT,&scroll,TRUE);
        rebuilding=false;if(focused_id){auto focus=GetDlgItem(hwnd,focused_id);if(!focus)focus=GetDlgItem(viewport,focused_id);if(focus)SetFocus(focus);}InvalidateRect(hwnd,nullptr,FALSE);
    }
    void scroll(int amount) {
        RECT r;GetClientRect(viewport,&r);int visible=static_cast<int>(r.bottom/factor());
        auto next=std::clamp(state().scroll+amount,0,std::max(0,content_height-visible));
        if(next!=state().scroll){capture();state().scroll=next;build();}
    }
    void tray(bool remove=false) {
        NOTIFYICONDATAW data{sizeof(data)};data.hWnd=hwnd;data.uID=1;data.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
        data.uCallbackMessage=tray_message;data.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(data.szTip,running?L"Контур: выполняется задача; туннель выключен":L"Контур: туннель выключен");
        if(remove){Shell_NotifyIconW(NIM_DELETE,&data);return;}
        if(!Shell_NotifyIconW(NIM_MODIFY,&data))Shell_NotifyIconW(NIM_ADD,&data);
    }
    void position() {
        MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);
        auto work=mi.rcWork;int width=static_cast<int>((work.right-work.left)*0.8),height=static_cast<int>((work.bottom-work.top)*0.75);
        int left=work.left+(work.right-work.left-width)/2,top=work.top+(work.bottom-work.top-height)/2;
        if(store)try {
            auto saved=store->get("placement");if(!saved.empty()){auto p=Json::parse(saved);auto f=GetDpiForWindow(hwnd)/96.0;
                width=std::clamp<LONG>(static_cast<int>(p.at("w").get<double>()*f),400,work.right-work.left);height=std::clamp<LONG>(static_cast<int>(p.at("h").get<double>()*f),360,work.bottom-work.top);
                left=std::clamp<LONG>(static_cast<int>(p.at("x").get<double>()*f),work.left,work.right-width);top=std::clamp<LONG>(static_cast<int>(p.at("y").get<double>()*f),work.top,work.bottom-height);}
        }catch(...){}
        SetWindowPos(hwnd,nullptr,left,top,width,height,SWP_NOZORDER);
    }
    void shutdown() {
        exiting=true;if(worker.joinable()){worker.request_stop();worker.join();}
        if(running){auto result=snapshot();persist(result);running=false;}
        if(store&&!IsIconic(hwnd))try {
            WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(hwnd,&p);auto f=GetDpiForWindow(hwnd)/96.0;auto r=p.rcNormalPosition;
            store->set("placement",Json({{"x",r.left/f},{"y",r.top/f},{"w",(r.right-r.left)/f},{"h",(r.bottom-r.top)/f}}).dump());
        }catch(...){}
        tray(true);DestroyWindow(hwnd);
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        switch(msg) {
        case WM_CREATE:
            viewport=CreateWindowExW(0,L"ContourViewport",L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,instance,this);
            colors();position();build();tray();return 0;
        case WM_PAINT:background.paint(hwnd);return 0;
        case WM_ERASEBKGND:return 1;
        case WM_SIZE:if(background.target)background.target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));build();return 0;
        case WM_DPICHANGED:{auto* rect=reinterpret_cast<RECT*>(lp);SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER);colors();build();return 0;}
        case WM_SETTINGCHANGE:colors();build();return 0;
        case WM_GETMINMAXINFO:{auto* limits=reinterpret_cast<MINMAXINFO*>(lp);limits->ptMinTrackSize={px(640),px(440)};return 0;}
        case WM_COMMAND:
            if(HIWORD(wp)==BN_CLICKED)if(auto it=actions.find(LOWORD(wp));it!=actions.end()){auto action=it->second;action();return 0;}break;
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{
            auto dc=reinterpret_cast<HDC>(wp);SetTextColor(dc,RGB((palette.text>>16)&255,(palette.text>>8)&255,palette.text&255));
            SetBkColor(dc,RGB((palette.panel>>16)&255,(palette.panel>>8)&255,palette.panel&255));
            SetDCBrushColor(dc,RGB((palette.panel>>16)&255,(palette.panel>>8)&255,palette.panel&255));return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));}
        case WM_MOUSEWHEEL:scroll(-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*60);return 0;
        case WM_VSCROLL:{int code=LOWORD(wp);if(code==SB_THUMBTRACK){SCROLLINFO s{sizeof(s),SIF_TRACKPOS};GetScrollInfo(hwnd,SB_VERT,&s);scroll(s.nTrackPos-state().scroll);}else scroll(code==SB_LINEUP?-40:code==SB_LINEDOWN?40:code==SB_PAGEUP?-240:240);return 0;}
        case progress_message:if(root==2)build();return 0;
        case done_message:finish();return 0;
        case tray_message:
            if(lp==WM_LBUTTONDBLCLK){ShowWindow(hwnd,SW_RESTORE);SetForegroundWindow(hwnd);}
            if(lp==WM_RBUTTONUP){auto menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,1,L"Открыть Контур");if(running)AppendMenuW(menu,MF_STRING,2,L"Остановить задачу");AppendMenuW(menu,MF_STRING,3,L"Выход");
                POINT p;GetCursorPos(&p);SetForegroundWindow(hwnd);int chosen=TrackPopupMenu(menu,TPM_RETURNCMD,p.x,p.y,0,hwnd,nullptr);DestroyMenu(menu);if(chosen==1){ShowWindow(hwnd,SW_RESTORE);SetForegroundWindow(hwnd);}if(chosen==2)cancel();if(chosen==3)shutdown();}return 0;
        case WM_QUERYENDSESSION:cancel();return TRUE;
        case WM_ENDSESSION:if(wp)shutdown();return 0;
        case WM_CLOSE:
            if(running){int choice=MessageBoxW(hwnd,L"Задача выполняется. Да — продолжить в трее. Нет — отменить задачу и выйти.",L"Контур",MB_YESNOCANCEL|MB_ICONQUESTION);
                if(choice==IDYES){ShowWindow(hwnd,SW_HIDE);return 0;}if(choice!=IDNO)return 0;}
            shutdown();return 0;
        case WM_DESTROY:PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);app->hwnd=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    if(app)try{return app->message(msg,wp,lp);}catch(const std::exception& e){app->rebuilding=false;MessageBoxW(hwnd,wide(e.what()).c_str(),L"Контур · действие не выполнено",MB_ICONERROR);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK viewport_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCCREATE){auto* app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(app&&msg==WM_PAINT){app->viewport_background.paint(hwnd);return 0;}
    if(app&&msg==WM_SIZE){if(app->viewport_background.target)app->viewport_background.target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));InvalidateRect(hwnd,nullptr,FALSE);}
    if(msg==WM_COMMAND||msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT||msg==WM_CTLCOLORBTN||msg==WM_MOUSEWHEEL)return SendMessageW(GetParent(hwnd),msg,wp,lp);
    if(msg==WM_ERASEBKGND)return 1;
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int run_ui(HINSTANCE instance,int show,const std::filesystem::path& directory) {
    auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized))return 2;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
    if(FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&factory))||
       FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(&writer)))) {
        MessageBoxW(nullptr,L"Direct2D / DirectWrite недоступны.",L"Контур",MB_ICONERROR);release(factory);CoUninitialize();return 2;
    }
    int code=0;
    try {
        App app(instance,directory);
        WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=window_proc;wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wc.lpszClassName=L"ContourScopeProWindow";RegisterClassExW(&wc);
        wc.lpfnWndProc=viewport_proc;wc.lpszClassName=L"ContourViewport";RegisterClassExW(&wc);
        auto hwnd=CreateWindowExW(0,L"ContourScopeProWindow",L"Contour Scope Pro · Windows 0.1.0-dev",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,1069,576,nullptr,nullptr,instance,&app);
        if(!hwnd)throw std::runtime_error("Window creation failed");
        ShowWindow(hwnd,show);UpdateWindow(hwnd);
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0) {
            if(msg.message==WM_KEYDOWN) {
                if(GetKeyState(VK_CONTROL)<0&&msg.wParam>='1'&&msg.wParam<='4'){app.navigate(static_cast<int>(msg.wParam-'1'));continue;}
                if(GetKeyState(VK_CONTROL)<0&&msg.wParam=='K'){if(app.input)SetFocus(app.input);continue;}
                if(msg.wParam==VK_ESCAPE&&!app.state().page.empty()){app.back();continue;}
                if(msg.wParam==VK_RETURN&&app.input&&GetFocus()==app.input) {
                    try{if(app.root==0)app.input_open();else if(app.root==1&&app.state().page.empty()){app.capture();app.build();}}
                    catch(const std::exception& e){MessageBoxW(hwnd,wide(e.what()).c_str(),L"Контур",MB_ICONERROR);}continue;
                }
                if((msg.wParam==VK_LEFT||msg.wParam==VK_RIGHT)&&GetDlgCtrlID(GetFocus())>=100&&GetDlgCtrlID(GetFocus())<=103) {
                    int tab=(GetDlgCtrlID(GetFocus())-100+(msg.wParam==VK_RIGHT?1:3))%4;app.navigate(tab);SetFocus(GetDlgItem(hwnd,100+tab));continue;
                }
            }
            if(!IsDialogMessageW(hwnd,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        }
        for(auto c:app.widgets)if(IsWindow(c))DestroyWindow(c);app.widgets.clear();
    }catch(const std::exception& e){MessageBoxW(nullptr,wide(e.what()).c_str(),L"Контур · ошибка запуска",MB_ICONERROR);code=2;}
    release(writer);release(factory);CoUninitialize();return code;
}
}
