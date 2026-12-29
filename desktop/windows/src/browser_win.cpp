#include "contour/browser_win.hpp"
#include "contour/platform.hpp"
#include <chrono>
#include <stdexcept>
#ifdef CONTOUR_HAVE_WEBVIEW2
#include <unknwn.h>
#include <objbase.h>
#include <oleauto.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <urlmon.h>
#include <sddl.h>
#include <algorithm>
#include <cctype>
#include <array>
#include <atomic>
#include <vector>
#include <cwctype>
#include <string_view>
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
using Microsoft::WRL::Make;
#endif
namespace contour {
#ifdef CONTOUR_HAVE_WEBVIEW2
namespace {
std::atomic<std::uint64_t> browser_session_sequence{0};
struct Bstr{BSTR value=nullptr;~Bstr(){SysFreeString(value);}};
struct TaskString{LPWSTR value=nullptr;~TaskString(){CoTaskMemFree(value);}};
std::string text(LPCWSTR value){return value?utf8(std::wstring(value)):std::string{};}
struct Parsed{std::string scheme,host;bool valid=false;};
Parsed parse_uri(const std::wstring& value){
    if(value.size()>4096)return {};
    ComPtr<IUri> uri;if(FAILED(CreateUri(value.c_str(),Uri_CREATE_CANONICALIZE,0,&uri)))return {};
    Bstr scheme,host;if(FAILED(uri->GetSchemeName(&scheme.value))||FAILED(uri->GetHost(&host.value)))return {};
    Parsed result{text(scheme.value),text(host.value),true};
    std::transform(result.scheme.begin(),result.scheme.end(),result.scheme.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    std::transform(result.host.begin(),result.host.end(),result.host.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return result;
}
bool env_override(){
    for(const wchar_t* key:{L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER",L"WEBVIEW2_USER_DATA_FOLDER",L"WEBVIEW2_RELEASE_CHANNELS",L"WEBVIEW2_CHANNEL_SEARCH_KIND"}){
        if(GetEnvironmentVariableW(key,nullptr,0)>1)return true;
    }
    for(HKEY root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}){
        for(const wchar_t* key:{L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\AdditionalBrowserArguments",L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\BrowserExecutableFolder",L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\UserDataFolder"}){
            HKEY handle=nullptr;if(RegOpenKeyExW(root,key,0,KEY_READ,&handle)==ERROR_SUCCESS){DWORD values=0;RegQueryInfoKeyW(handle,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&values,nullptr,nullptr,nullptr,nullptr);RegCloseKey(handle);if(values)return true;}
        }
        for(const wchar_t* value:{L"ProxyMode",L"ProxyServer",L"ProxyPacUrl",L"ProxySettings"}){DWORD size=0;if(RegGetValueW(root,L"SOFTWARE\\Policies\\Microsoft\\Edge",value,RRF_RT_ANY,nullptr,nullptr,&size)==ERROR_SUCCESS&&size)return true;}
    }
    return false;
}
// Hold every local directory against rename/delete while WebView2 executes the operation.
struct DirectoryChain{
    std::vector<HANDLE> handles;std::wstring final_path;BY_HANDLE_FILE_INFORMATION info{};
    ~DirectoryChain(){for(auto h:handles)CloseHandle(h);}
    DirectoryChain()=default;DirectoryChain(const DirectoryChain&)=delete;DirectoryChain& operator=(const DirectoryChain&)=delete;
};
bool equal_path(std::wstring_view a,std::wstring_view b){return a.size()==b.size()&&CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;}
bool open_directory_chain(std::filesystem::path path,DirectoryChain& chain){
    auto raw=path.make_preferred().wstring();if(raw.size()<3||!iswalpha(raw[0])||raw[1]!=L':'||raw[2]!=L'\\'||raw.find(L':',2)!=std::wstring::npos)return false;
    auto drive=raw.substr(0,3);const auto type=GetDriveTypeW(drive.c_str());if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)return false;
    auto current=std::filesystem::path(drive);
    for(const auto& part:path.relative_path()){
        auto name=part.wstring();if(name.empty()||name==L"."||name==L".."||name.back()==L'.'||name.back()==L' '||name.find_first_of(L"<>:\"|?*")!=std::wstring::npos)return false;
        current/=part;
        HANDLE h=CreateFileW(current.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;try{chain.handles.push_back(h);}catch(...){CloseHandle(h);throw;}
        if(!GetFileInformationByHandle(h,&chain.info)||(chain.info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!(chain.info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return false;
    }
    if(chain.handles.empty())return false;
    wchar_t final_name[32768]{};auto n=GetFinalPathNameByHandleW(chain.handles.back(),final_name,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(n<7||n>=32768||std::wstring_view(final_name,n).substr(0,4)!=L"\\\\?\\"||final_name[5]!=L':'||final_name[6]!=L'\\')return false;
    chain.final_path.assign(final_name,n);return true;
}
bool same_directory(const DirectoryChain& a,const DirectoryChain& b){
    return equal_path(a.final_path,b.final_path)&&a.info.dwVolumeSerialNumber==b.info.dwVolumeSerialNumber&&a.info.nFileIndexHigh==b.info.nFileIndexHigh&&a.info.nFileIndexLow==b.info.nFileIndexLow;
}
struct ClearScope{DirectoryChain expected,actual,profile;ComPtr<ICoreWebView2Profile2> api;};
struct ClearIdentity{std::wstring root,profile;BY_HANDLE_FILE_INFORMATION root_info{},profile_info{};};
bool same_identity(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b){return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow;}
bool clear_override(){
    if(env_override())return true;
    for(const wchar_t* key:{L"WEBVIEW2_PIPE_FOR_SCRIPT_DEBUGGER",L"WEBVIEW2_WAIT_FOR_SCRIPT_DEBUGGER",L"WEBVIEW2_USER_DATA_FOLDER",L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER"}){
        SetLastError(ERROR_SUCCESS);if(GetEnvironmentVariableW(key,nullptr,0)||GetLastError()!=ERROR_ENVVAR_NOT_FOUND)return true;
    }
    // Any policy entries in these groups, or ambiguous registry access, prevent clearing.
    for(HKEY root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})for(const wchar_t* sub:{L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\UserDataFolder",L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\BrowserExecutableFolder",L"SOFTWARE\\Policies\\Microsoft\\Edge\\WebView2\\AdditionalBrowserArguments"}){
        HKEY key=nullptr;auto status=RegOpenKeyExW(root,sub,0,KEY_READ,&key);
        if(status==ERROR_FILE_NOT_FOUND||status==ERROR_PATH_NOT_FOUND)continue;
        if(status!=ERROR_SUCCESS)return true;
        DWORD values=0,children=0;status=RegQueryInfoKeyW(key,nullptr,nullptr,nullptr,&children,nullptr,nullptr,&values,nullptr,nullptr,nullptr,nullptr);RegCloseKey(key);
        if(status!=ERROR_SUCCESS||values||children)return true;
    }
    return false;
}
std::filesystem::path private_profile(const std::filesystem::path& base){
    GUID guid{};wchar_t id[40]{};if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,id,40))throw std::runtime_error("Browser profile identity");
    auto path=base/(L"BrowserPrivate-"+std::wstring(id));
    HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))throw std::runtime_error("Browser profile user");
    struct Token{HANDLE h;~Token(){CloseHandle(h);}} token_owner{token};
    DWORD size=0;GetTokenInformation(token,TokenUser,nullptr,0,&size);if(!size||size>65536)throw std::runtime_error("Browser profile SID");
    std::vector<unsigned char> bytes(size);if(!GetTokenInformation(token,TokenUser,bytes.data(),size,&size))throw std::runtime_error("Browser profile SID");
    LPWSTR sid=nullptr;if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid,&sid))throw std::runtime_error("Browser profile SID");
    struct Memory{HLOCAL p;~Memory(){if(p)LocalFree(p);}} sid_owner{sid};
    std::wstring sddl=L"O:"+std::wstring(sid)+L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;"+std::wstring(sid)+L")";
    PSECURITY_DESCRIPTOR desc=nullptr;if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&desc,nullptr))throw std::runtime_error("Browser profile ACL");
    Memory memory{desc};SECURITY_ATTRIBUTES sa{sizeof(sa),desc,FALSE};
    if(!CreateDirectoryW(path.c_str(),&sa))throw std::runtime_error("Private browser profile unavailable");
    return path;
}
struct Session:std::enable_shared_from_this<Session>{
    HWND notify{},surface{};UINT message=0;BrowserSnapshot state;BrowserProxyBridge bridge;
    std::filesystem::path profile;bool unique_profile=false,closed=false,configured=false,verified=false,probe_completed=false,page_navigation_pending=false,pending_document=false,history_traversal_pending=false;std::string last_completed_source;int last_completed_http=0;
    std::chrono::steady_clock::time_point probe_deadline,startup_deadline;std::string queued;UINT64 probe_navigation_id=0,active_navigation_id=0;
    int width=0,height=0;
    std::shared_ptr<BrowserDataReceipt> data_receipt;std::shared_ptr<ClearScope> clear_scope;std::shared_ptr<std::weak_ptr<ClearScope>> outstanding_clear;std::optional<ClearIdentity> initial_clear_identity;bool clear_start_override=true;
    std::chrono::steady_clock::time_point clear_deadline{};UINT64 clear_navigation=0;bool history_stack_disabled=false;
    bool clearing()const{return data_receipt&&data_receipt->pending();}
    void clear_finish(BrowserDataPhase phase,std::string detail){
        data_receipt->phase=phase;data_receipt->detail=std::move(detail);clear_scope.reset();state.detail=data_receipt->detail;post();
    }
    bool prove_clear_scope(bool initial=false)noexcept{
        try{if(private_mode()||!configured||!web||!environment||clear_start_override||clear_override()||(!initial&&!initial_clear_identity))return false;
        auto scope=std::make_shared<ClearScope>();ComPtr<ICoreWebView2Environment7> e7;ComPtr<ICoreWebView2_13> w13;ComPtr<ICoreWebView2Profile> p;TaskString folder,actual_profile;BOOL inprivate=TRUE;
        if(FAILED(environment.As(&e7))||FAILED(e7->get_UserDataFolder(&folder.value))||!folder.value||
           FAILED(web.As(&w13))||FAILED(w13->get_Profile(&p))||!p||FAILED(p->get_IsInPrivateModeEnabled(&inprivate))||inprivate||
           FAILED(p->get_ProfilePath(&actual_profile.value))||!actual_profile.value||FAILED(p.As(&scope->api)))return false;
        if(!equal_path(profile.filename().wstring(),L"BrowserWeb")||!open_directory_chain(profile,scope->expected)||
           !open_directory_chain(folder.value,scope->actual)||!same_directory(scope->expected,scope->actual)||
           !open_directory_chain(actual_profile.value,scope->profile))return false;
        auto prefix=scope->expected.final_path+L"\\";
        if(scope->profile.final_path.size()<=prefix.size()||!equal_path(std::wstring_view(scope->profile.final_path).substr(0,prefix.size()),prefix))return false;
        if(initial){initial_clear_identity=ClearIdentity{scope->expected.final_path,scope->profile.final_path,scope->expected.info,scope->profile.info};return true;}
        const auto& known=*initial_clear_identity;
        if(!equal_path(known.root,scope->expected.final_path)||!equal_path(known.profile,scope->profile.final_path)||!same_identity(known.root_info,scope->expected.info)||!same_identity(known.profile_info,scope->profile.info))return false;
        clear_scope=std::move(scope);return true;
        }catch(...){return false;}
    }
    void submit_clear()noexcept{
        try{
        if(!clearing()||data_receipt->phase!=BrowserDataPhase::preparing)return;
        if(!prove_clear_scope()){clear_finish(BrowserDataPhase::refused,"Очистка отменена: собственный профиль не подтверждён или API недоступен");return;}
        auto kind=data_receipt->kind;COREWEBVIEW2_BROWSING_DATA_KINDS mask=COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE;
        if(kind==BrowserDataKind::site_data)mask=COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_SITE;
        if(kind==BrowserDataKind::history)mask=COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY;
        auto id=data_receipt->operation;auto weak=weak_from_this();
        data_receipt->phase=BrowserDataPhase::clearing;data_receipt->detail="WebView2 очищает выбранные данные…";clear_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto operation_scope=clear_scope;*outstanding_clear=operation_scope;auto api=operation_scope->api;operation_scope->api.Reset(); // callback retains directory locks, not API reference
        auto hr=api->ClearBrowsingData(mask,Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>([weak,id,operation_scope](HRESULT result)->HRESULT{
            (void)operation_scope;try{auto s=weak.lock();if(!s||s->closed||!s->data_receipt||!s->data_receipt->complete(id,result==S_OK))return S_OK;
            if(result==S_OK&&s->data_receipt->kind==BrowserDataKind::history){s->history_stack_disabled=true;s->update_nav();}
            s->clear_finish(result==S_OK?BrowserDataPhase::succeeded:BrowserDataPhase::failed,result==S_OK?"WebView2 подтвердил очистку выбранных данных":"WebView2 не подтвердил очистку · HRESULT "+std::to_string(static_cast<unsigned long>(result)));return S_OK;
            }catch(...){return E_FAIL;}
        }).Get());
        if(FAILED(hr))clear_finish(BrowserDataPhase::failed,"WebView2 отклонил очистку · HRESULT "+std::to_string(static_cast<unsigned long>(hr)));else post();
        }catch(...){if(data_receipt&&data_receipt->pending()){data_receipt->abandon();clear_scope.reset();try{data_receipt->detail="Очистка не подтверждена: внутренняя ошибка";state.detail=data_receipt->detail;}catch(...){}post();}}
    }
    bool begin_clear(BrowserDataKind kind){
        if(clearing()||(data_receipt&&data_receipt->phase==BrowserDataPhase::uncertain))return false;
        if(outstanding_clear&&!outstanding_clear->expired()){data_receipt->phase=BrowserDataPhase::uncertain;data_receipt->detail="Предыдущая очистка ещё не освобождена WebView2";state.detail=data_receipt->detail;post();return false;}
        static std::atomic<std::uint64_t> operations{0};
        *data_receipt={BrowserDataPhase::preparing,kind,++operations,"Подготовка локальной очистки…"};
        if(private_mode()||state.phase!=BrowserPhase::ready||page_navigation_pending||!prove_clear_scope()){
            clear_finish(BrowserDataPhase::refused,"Очистка недоступна: нужен обычный собственный профиль WebView2 без внешней настройки");return false;
        }
        clear_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);clear_navigation=0;history_traversal_pending=false;last_completed_source.clear();last_completed_http=0;state.http_code=0;state.title.clear();state.detail=data_receipt->detail;
        if(FAILED(web->Navigate(L"about:blank"))){clear_finish(BrowserDataPhase::failed,"Не удалось закрыть активную страницу; очистка не запускалась");return false;}post();return true;
    }
    ComPtr<ICoreWebView2Environment> environment;ComPtr<ICoreWebView2Controller> controller;ComPtr<ICoreWebView2> web;
    void post(){if(!closed&&notify)PostMessageW(notify,message,0,0);}
    void error(const std::string& detail,BrowserPhase phase=BrowserPhase::error){state.phase=phase;state.detail=detail;if(!configured&&private_mode())bridge.stop();post();}
    bool private_mode()const{return state.mode!=BrowserMode::web;}
    bool allow(const std::wstring& uri)const{
        if(uri==L"about:blank")return !private_mode()||verified;
        auto parsed=parse_uri(uri);if(!parsed.valid||(parsed.scheme!="http"&&parsed.scheme!="https")||parsed.host.empty())return false;
        if(!private_mode())return true;
        if(!verified)return parsed.scheme=="http"&&parsed.host==bridge.probe_host();
        return bridge.alive()&&browser_private_host_allowed(state.mode,parsed.host);
    }
    bool allow_resource(const std::wstring& uri)const{return uri.starts_with(L"data:")||uri.starts_with(L"blob:")||allow(uri);}
    void navigate(std::string url){
        if(clearing())return;
        if(url.find("://")==std::string::npos)url=(private_mode()&&(url.find(".onion")!=std::string::npos||url.find(".i2p")!=std::string::npos)?"http://":"https://")+url;
        const auto value=wide(url);
        if(!allow(value)&&!(private_mode()&&!verified&&browser_private_host_allowed(state.mode,parse_uri(value).host)&&(parse_uri(value).scheme=="http"||parse_uri(value).scheme=="https"))){error("Адрес не разрешён в выбранном режиме");return;}
        if(!configured){if(state.phase==BrowserPhase::starting)queued=std::move(url);return;}
        if(!web||(private_mode()&&!verified)){queued=std::move(url);return;}
        active_navigation_id=0;page_navigation_pending=true;pending_document=false;history_traversal_pending=false;state.address=url;state.http_code=0;state.phase=BrowserPhase::loading;state.detail="Загрузка…";
        if(FAILED(web->Navigate(value.c_str()))){page_navigation_pending=false;error("Не удалось открыть адрес");}else post();
    }
    void geometry(){if(controller){RECT r{0,0,width,height};controller->put_Bounds(r);}}
    void update_nav(){
        if(!web)return;BOOL back=FALSE,forward=FALSE;web->get_CanGoBack(&back);web->get_CanGoForward(&forward);state.can_back=back&&!history_stack_disabled;state.can_forward=forward&&!history_stack_disabled;
    }
    void try_probe(){
        if(!private_mode()||verified||!probe_completed||!web)return;
        TaskString title;web->get_DocumentTitle(&title.value);
        if(text(title.value)!=bridge.probe_title()||!bridge.probe_observed())return;
        verified=true;state.phase=BrowserPhase::ready;state.detail="Локальный SOCKS-маршрут подтверждён. JS и внешние схемы отключены.";
        state.title.clear();state.address.clear();state.http_code=0;
        auto next=std::move(queued);queued.clear();
        if(!next.empty())navigate(std::move(next));else web->Navigate(L"about:blank");post();
    }
    void configure(){
        auto weak=weak_from_this();ComPtr<ICoreWebView2Settings> settings;
        if(FAILED(web->get_Settings(&settings))||!settings){error("Настройки браузера недоступны");return;}
        if(FAILED(settings->put_AreHostObjectsAllowed(FALSE))||FAILED(settings->put_IsWebMessageEnabled(FALSE))||FAILED(settings->put_AreDevToolsEnabled(FALSE))){error("Изоляция браузера недоступна");return;}
        settings->put_AreDefaultContextMenusEnabled(FALSE);settings->put_IsStatusBarEnabled(FALSE);
        if(private_mode()){BOOL js=TRUE;if(FAILED(settings->put_IsScriptEnabled(FALSE))||FAILED(settings->get_IsScriptEnabled(&js))||js){error("Не удалось отключить JavaScript в приватном режиме");return;}}
        ComPtr<ICoreWebView2Settings4> settings4;if(SUCCEEDED(settings.As(&settings4))){settings4->put_IsPasswordAutosaveEnabled(FALSE);settings4->put_IsGeneralAutofillEnabled(FALSE);}
        EventRegistrationToken token{};
        if(FAILED(web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([weak](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{
            auto s=weak.lock();if(!s||s->closed){args->put_Cancel(TRUE);return S_OK;}TaskString uri;args->get_Uri(&uri.value);
            if(s->clearing()){
                if(s->data_receipt->phase!=BrowserDataPhase::preparing||s->clear_navigation||!uri.value||std::wstring_view(uri.value)!=L"about:blank"||FAILED(args->get_NavigationId(&s->clear_navigation))||!s->clear_navigation)args->put_Cancel(TRUE);
                return S_OK;
            }
            if(!uri.value||!s->allow(uri.value)){args->put_Cancel(TRUE);s->state.detail="Навигация заблокирована правилами режима";s->post();}
            else if(s->private_mode()&&!s->verified&&parse_uri(uri.value).host==s->bridge.probe_host())args->get_NavigationId(&s->probe_navigation_id);
            else if(!s->private_mode()||s->verified){s->page_navigation_pending=true;s->pending_document=true;s->active_navigation_id=0;UINT64 navigation=0;if(SUCCEEDED(args->get_NavigationId(&navigation))&&navigation)s->active_navigation_id=navigation;if(!s->private_mode()){s->state.phase=BrowserPhase::loading;s->state.http_code=0;s->state.detail="Загрузка…";s->post();}}
            return S_OK;
        }).Get(),&token))){error("Не удалось подключить контроль навигации");return;}
        if(FAILED(web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([weak](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT{
            auto s=weak.lock();if(!s||s->closed)return S_OK;BOOL success=FALSE;args->get_IsSuccess(&success);int http=0;
            ComPtr<ICoreWebView2NavigationCompletedEventArgs2> args2;if(SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&args2))))args2->get_HttpStatusCode(&http);
            if(s->clearing()){
                try{UINT64 id=0;if(s->data_receipt->phase!=BrowserDataPhase::preparing||FAILED(args->get_NavigationId(&id))||!s->clear_navigation||id!=s->clear_navigation)return S_OK;
                TaskString source;if(!success||FAILED(s->web->get_Source(&source.value))||!source.value||std::wstring_view(source.value)!=L"about:blank"){s->clear_finish(BrowserDataPhase::failed,"Не подтверждена пустая страница; очистка не запускалась");return S_OK;}
                s->state.address="about:blank";s->state.title.clear();s->state.http_code=0;s->page_navigation_pending=false;s->pending_document=false;s->history_traversal_pending=false;s->active_navigation_id=0;s->update_nav();s->submit_clear();return S_OK;
                }catch(...){s->data_receipt->abandon();s->clear_scope.reset();s->post();return E_FAIL;}
            }
            if(s->private_mode()&&!s->verified){
                UINT64 id=0;if(FAILED(args->get_NavigationId(&id))||!s->probe_navigation_id||id!=s->probe_navigation_id)return S_OK;
                if(!success||http!=200){COREWEBVIEW2_WEB_ERROR_STATUS code{};args->get_WebErrorStatus(&code);s->error("Проверка приватного прокси не пройдена (HTTP "+std::to_string(http)+", WebView "+std::to_string(static_cast<int>(code))+", "+s->bridge.probe_diagnostics()+")");s->configured=false;if(s->controller)s->controller->Close();s->bridge.stop();return S_OK;}
                s->probe_completed=true;s->try_probe();return S_OK;
            }
            UINT64 navigation=0;if(FAILED(args->get_NavigationId(&navigation))||!s->pending_document||!s->active_navigation_id||navigation!=s->active_navigation_id)return S_OK;s->page_navigation_pending=false;s->pending_document=false;s->history_traversal_pending=false;
            TaskString source,title;s->web->get_Source(&source.value);s->web->get_DocumentTitle(&title.value);
            s->state.address=text(source.value);s->state.title=text(title.value);s->state.http_code=http;
            if(success){++s->state.completed_navigation;if(!s->private_mode()){s->last_completed_source=s->state.address;s->last_completed_http=http;}s->state.phase=BrowserPhase::ready;s->state.detail=http?"HTTP "+std::to_string(http):"Страница загружена";}
            else{COREWEBVIEW2_WEB_ERROR_STATUS code{};args->get_WebErrorStatus(&code);s->state.phase=BrowserPhase::error;s->state.detail="Ошибка навигации ("+std::to_string(static_cast<int>(code))+", HTTP "+std::to_string(http)+(s->private_mode()?", "+s->bridge.probe_diagnostics():"")+")";}
            s->update_nav();s->post();return S_OK;
        }).Get(),&token))){error("Контроль результата навигации недоступен");return;}

        // A same-document history/fragment location has no new HTTP completion.
        // Keep the prior successful document evidence, update the actual source only;
        // never increment the origin-history sequence or borrow another origin.
        web->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>([weak](ICoreWebView2* sender,ICoreWebView2SourceChangedEventArgs* args)->HRESULT{
            auto s=weak.lock();if(!s||s->closed||s->clearing()||s->private_mode()||!s->state.completed_navigation||s->last_completed_http<200||s->last_completed_http>=400)return S_OK;
            BOOL new_document=TRUE;if(FAILED(args->get_IsNewDocument(&new_document)))return S_OK;
            if(new_document){s->history_traversal_pending=false;return S_OK;}
            // Actual SourceChanged explicitly confirms a same-document history traversal.
            // NavigationStarting alone may be fired even for native GoBack/GoForward.
            if(s->pending_document&&!s->history_traversal_pending)return S_OK;
            try{TaskString source;if(FAILED(sender->get_Source(&source.value))||!source.value)return S_OK;auto actual=text(source.value);
                if(Url::parse(actual).origin()!=Url::parse(s->last_completed_source).origin())return S_OK;
                if(s->state.phase!=BrowserPhase::ready&&!(s->state.phase==BrowserPhase::loading&&s->page_navigation_pending&&(s->history_traversal_pending||s->state.address==actual)))return S_OK;
                s->history_traversal_pending=false;s->pending_document=false;s->active_navigation_id=0;s->page_navigation_pending=false;s->state.address=std::move(actual);s->state.phase=BrowserPhase::ready;s->state.http_code=s->last_completed_http;s->state.detail="Адрес внутри загруженной страницы";s->update_nav();s->post();
            }catch(...){}return S_OK;
        }).Get(),&token);
        web->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>([weak](ICoreWebView2*,IUnknown*)->HRESULT{auto s=weak.lock();if(s&&!s->closed&&!s->private_mode()){s->update_nav();s->post();}return S_OK;}).Get(),&token);
        web->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>([weak](ICoreWebView2* sender,IUnknown*)->HRESULT{
            auto s=weak.lock();if(!s||s->closed)return S_OK;if(s->private_mode()&&!s->verified){s->try_probe();return S_OK;}
            TaskString title;sender->get_DocumentTitle(&title.value);s->state.title=text(title.value);s->post();return S_OK;
        }).Get(),&token);
        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([weak](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT{
            args->put_Handled(TRUE);auto s=weak.lock();if(!s||s->closed)return S_OK;TaskString uri;BOOL initiated=FALSE;args->get_IsUserInitiated(&initiated);args->get_Uri(&uri.value);
            if(initiated&&uri.value&&s->allow(uri.value))s->navigate(text(uri.value));return S_OK;
        }).Get(),&token);
        if(FAILED(web->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* args)->HRESULT{args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);return S_OK;}).Get(),&token))){error("Контроль разрешений браузера недоступен");return;}
        ComPtr<ICoreWebView2_4> w4;if(SUCCEEDED(web.As(&w4)))w4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>([weak](ICoreWebView2*,ICoreWebView2DownloadStartingEventArgs* args)->HRESULT{args->put_Cancel(TRUE);if(auto s=weak.lock()){s->state.detail="Загрузки из встроенного браузера пока отключены";s->post();}return S_OK;}).Get(),&token);
        ComPtr<ICoreWebView2_18> w18;
        if(FAILED(web.As(&w18))||FAILED(w18->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>([](ICoreWebView2*,ICoreWebView2LaunchingExternalUriSchemeEventArgs* args)->HRESULT{args->put_Cancel(TRUE);return S_OK;}).Get(),&token))){error("Системный браузер слишком стар для безопасного режима");return;}
        ComPtr<ICoreWebView2_14> w14;if(SUCCEEDED(web.As(&w14)))w14->add_ServerCertificateErrorDetected(Callback<ICoreWebView2ServerCertificateErrorDetectedEventHandler>([](ICoreWebView2*,ICoreWebView2ServerCertificateErrorDetectedEventArgs* args)->HRESULT{args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);return S_OK;}).Get(),&token);
        // Include all request sources, including iframes and workers. Private mode fails
        // closed if the installed runtime cannot apply this filter.
        ComPtr<ICoreWebView2_22> w22;HRESULT filter=E_NOINTERFACE;
        if(SUCCEEDED(web.As(&w22)))filter=w22->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL);
        else if(!private_mode())filter=web->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        if(FAILED(filter)){error("Контроль сетевых запросов недоступен");return;}
        if(FAILED(web->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>([weak](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* args)->HRESULT{
            auto s=weak.lock();if(!s||s->closed)return E_ABORT;
            ComPtr<ICoreWebView2WebResourceRequest> request;TaskString uri;
            if(FAILED(args->get_Request(&request))||!request||FAILED(request->get_Uri(&uri.value))||!uri.value||(s->clearing()&&std::wstring_view(uri.value)!=L"about:blank")||!s->allow_resource(uri.value)){
                ComPtr<ICoreWebView2WebResourceResponse> response;
                if(FAILED(s->environment->CreateWebResourceResponse(nullptr,403,L"Blocked",L"Content-Type: text/plain",&response))||!response)return E_ABORT;
                return args->put_Response(response.Get());
            }return S_OK;
        }).Get(),&token))){error("Не удалось подключить фильтр ресурсов");return;}
        configured=true;if(!private_mode())(void)prove_clear_scope(true);geometry();controller->put_IsVisible(TRUE);
        if(private_mode()){
            state.phase=BrowserPhase::verifying;state.detail="Проверка локального SOCKS-маршрута…";probe_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);
            const auto url=wide("http://"+bridge.probe_host()+"/");if(FAILED(web->Navigate(url.c_str())))error("Проверка приватного шлюза не запустилась");
        }else{
            verified=true;state.phase=BrowserPhase::ready;state.detail="Системный WebView2 готов";auto next=std::move(queued);queued.clear();if(!next.empty())navigate(std::move(next));
        }
        post();
    }
    void got_environment(HRESULT result,ICoreWebView2Environment* env){
        if(closed||state.phase!=BrowserPhase::starting)return;if(FAILED(result)||!env){error("Не удалось создать среду WebView2 · HRESULT "+std::to_string(static_cast<unsigned long>(result)));return;}
        state.detail="Запуск встроенного браузера · создание контроллера…";post();environment=env;auto weak=weak_from_this();
        auto cb=Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([weak](HRESULT hr,ICoreWebView2Controller* value)->HRESULT{
            auto s=weak.lock();if(!s||s->closed||s->state.phase!=BrowserPhase::starting){if(value)value->Close();return S_OK;}
            if(FAILED(hr)||!value){s->error("Не удалось открыть контроллер WebView2 · HRESULT "+std::to_string(static_cast<unsigned long>(hr)));return S_OK;}
            s->controller=value;if(FAILED(value->get_CoreWebView2(&s->web))||!s->web){s->error("Встроенный браузер недоступен");return S_OK;}s->configure();return S_OK;
        });
        HRESULT hr=E_NOINTERFACE;
        if(private_mode()){
            ComPtr<ICoreWebView2Environment10> e10;ComPtr<ICoreWebView2ControllerOptions> options;
            if(SUCCEEDED(environment.As(&e10))&&SUCCEEDED(e10->CreateCoreWebView2ControllerOptions(&options))&&SUCCEEDED(options->put_IsInPrivateModeEnabled(TRUE)))hr=e10->CreateCoreWebView2ControllerWithOptions(surface,options.Get(),cb.Get());
        }else hr=environment->CreateCoreWebView2Controller(surface,cb.Get());
        if(FAILED(hr))error("Установленный браузер не поддерживает нужный режим · HRESULT "+std::to_string(static_cast<unsigned long>(hr)));
    }
    void close()noexcept{
        if(clearing()){data_receipt->abandon();data_receipt->detail="Очистка не подтверждена: сеанс закрыт";}closed=true;configured=false;if(controller)controller->Close();web.Reset();controller.Reset();environment.Reset();clear_scope.reset();bridge.stop();
        if(unique_profile&&!profile.empty()){std::error_code ec;std::filesystem::remove_all(profile,ec);} // only fresh app-owned private profile
    }
    ~Session(){close();}
};
}
struct NativeBrowser::Impl{
    HWND notify,surface;UINT message;std::shared_ptr<Session> session;BrowserSnapshot fallback;std::uint64_t generation=0;std::shared_ptr<BrowserDataReceipt> data=std::make_shared<BrowserDataReceipt>();std::shared_ptr<std::weak_ptr<ClearScope>> outstanding_clear=std::make_shared<std::weak_ptr<ClearScope>>();
    Impl(HWND n,UINT m,HWND s):notify(n),surface(s),message(m){}
};
NativeBrowser::NativeBrowser(HWND n,UINT m,HWND s):p_(std::make_unique<Impl>(n,m,s)){}
NativeBrowser::~NativeBrowser(){close();}
void NativeBrowser::start(const std::filesystem::path& data,BrowserMode mode,unsigned short upstream){
    close();p_->generation=++browser_session_sequence;auto state=std::make_shared<Session>();p_->session=state;p_->data=std::make_shared<BrowserDataReceipt>();state->data_receipt=p_->data;state->outstanding_clear=p_->outstanding_clear;state->notify=p_->notify;state->message=p_->message;state->surface=p_->surface;state->state.mode=mode;state->state.phase=BrowserPhase::starting;state->state.detail="Запуск встроенного браузера · создание среды WebView2…";state->startup_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    try{
        TaskString version;auto version_hr=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version.value);if(FAILED(version_hr)||!version.value){auto missing=version_hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)||version_hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)||version_hr==HRESULT_FROM_WIN32(ERROR_NOT_FOUND)||(SUCCEEDED(version_hr)&&!version.value);state->error(missing?"Системный WebView2 Runtime отсутствует; установка не выполняется":"Проверка WebView2 Runtime: HRESULT "+std::to_string(static_cast<unsigned long>(version_hr)),missing?BrowserPhase::unavailable:BrowserPhase::error);return;}
        RECT rc{};GetClientRect(state->surface,&rc);state->width=rc.right;state->height=rc.bottom;
        auto opts=Make<CoreWebView2EnvironmentOptions>();if(!opts)throw std::runtime_error("Параметры браузера недоступны");
        opts->put_TargetCompatibleBrowserVersion(L"120.0.0.0");
        if(FAILED(opts->put_AllowSingleSignOnUsingOSPrimaryAccount(FALSE)))throw std::runtime_error("Не удалось отключить системный вход браузера");
        ComPtr<ICoreWebView2EnvironmentOptions2> opt2;if(FAILED(opts.As(&opt2))||FAILED(opt2->put_ExclusiveUserDataFolderAccess(TRUE)))throw std::runtime_error("Изоляция профиля браузера недоступна");
        ComPtr<ICoreWebView2EnvironmentOptions6> opt6;if(FAILED(opts.As(&opt6))||FAILED(opt6->put_AreBrowserExtensionsEnabled(FALSE)))throw std::runtime_error("Не удалось отключить расширения браузера");
        std::wstring flags=L"--disable-background-networking --disable-sync --no-first-run";
        if(mode!=BrowserMode::web){
            if(env_override())throw std::runtime_error("Приватный режим заблокирован: обнаружена внешняя настройка WebView2/Proxy");
            state->profile=private_profile(data);state->unique_profile=true;state->bridge.start(mode,upstream);
            flags+=L" --proxy-server=socks5://127.0.0.1:"+std::to_wstring(state->bridge.port())+L" --proxy-bypass-list=\"<-loopback>\" --host-resolver-rules=\"MAP * ~NOTFOUND, EXCLUDE 127.0.0.1\" --disable-quic --force-webrtc-ip-handling-policy=disable_non_proxied_udp --dns-prefetch-disable --disable-features=HttpsUpgrades,HttpsFirstModeIncognito,HttpsFirstBalancedMode";
        }else{state->clear_start_override=clear_override();state->profile=std::filesystem::absolute(data/L"BrowserWeb");std::filesystem::create_directories(state->profile);}
        if(FAILED(opts->put_AdditionalBrowserArguments(flags.c_str())))throw std::runtime_error("Параметры браузера отклонены");
        auto weak=std::weak_ptr<Session>(state);
        auto cb=Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([weak](HRESULT hr,ICoreWebView2Environment* env)->HRESULT{if(auto s=weak.lock())s->got_environment(hr,env);return S_OK;});
        auto starting_hr=CreateCoreWebView2EnvironmentWithOptions(nullptr,state->profile.c_str(),opts.Get(),cb.Get());if(FAILED(starting_hr))state->error("Не удалось начать создание среды WebView2 · HRESULT "+std::to_string(static_cast<unsigned long>(starting_hr)));
    }catch(const std::exception& e){state->error(e.what());}
    state->post();
}
void NativeBrowser::navigate(std::string url){if(p_->session)p_->session->navigate(std::move(url));}
void NativeBrowser::back(){if(auto s=p_->session;s&&s->web&&!s->clearing()&&!s->history_stack_disabled&&(!s->private_mode()||s->verified)){BOOL ok=FALSE;s->web->get_CanGoBack(&ok);if(ok){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=true;s->active_navigation_id=0;if(FAILED(s->web->GoBack()))s->history_traversal_pending=false;}}}
void NativeBrowser::forward(){if(auto s=p_->session;s&&s->web&&!s->clearing()&&!s->history_stack_disabled&&(!s->private_mode()||s->verified)){BOOL ok=FALSE;s->web->get_CanGoForward(&ok);if(ok){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=true;s->active_navigation_id=0;if(FAILED(s->web->GoForward()))s->history_traversal_pending=false;}}}
void NativeBrowser::reload(){if(auto s=p_->session;s&&s->web&&!s->clearing()){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=false;s->active_navigation_id=0;(void)s->web->Reload();}}
void NativeBrowser::stop_loading(){if(auto s=p_->session;s&&s->web&&!s->clearing()){s->history_traversal_pending=false;s->web->Stop();}}
void NativeBrowser::resize(int width,int height){if(auto s=p_->session){s->width=width;s->height=height;s->geometry();}}
void NativeBrowser::close()noexcept{p_->generation=0;if(p_->session){p_->session->close();p_->session.reset();}p_->fallback={};}
std::optional<BrowserPageSource> NativeBrowser::confirmed_page_source()const{
    try{
        const auto s=p_->session;if(!s||s->closed||!s->configured||s->clearing()||s->private_mode()||!s->web||s->page_navigation_pending||s->state.phase!=BrowserPhase::ready||!s->state.completed_navigation||s->state.http_code<200||s->state.http_code>=400||!p_->generation)return {};
        TaskString source;if(FAILED(s->web->get_Source(&source.value))||!source.value)return {};
        auto actual=text(source.value);const auto completed=Url::parse(s->last_completed_source),current=Url::parse(actual);
        if(completed.origin()!=current.origin())return {}; // cannot borrow another document's completed HTTP receipt
        const bool same_document=actual!=s->last_completed_source;
        return BrowserPageSource{BrowserMode::web,std::move(actual),p_->generation,s->state.completed_navigation,same_document};
    }catch(...){return {};}
}
std::optional<std::string> browser_runtime_version(){TaskString version;const auto hr=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version.value);if(FAILED(hr)||!version.value)return {};auto value=text(version.value);if(value.empty()||value.size()>100)return {};return value;}
bool NativeBrowser::clear_browser_data(BrowserDataKind kind){return p_->session&&p_->session->begin_clear(kind);}
BrowserDataReceipt NativeBrowser::browser_data_receipt()const{return *p_->data;}
std::uint64_t NativeBrowser::ordinary_data_session()const noexcept{auto s=p_->session;return s&&!s->closed&&s->configured&&!s->private_mode()&&s->state.phase==BrowserPhase::ready&&!s->clearing()?p_->generation:0;}
BrowserSnapshot NativeBrowser::snapshot(){
    auto s=p_->session;if(!s)return p_->fallback;
    if(s->clearing()&&std::chrono::steady_clock::now()>s->clear_deadline){s->data_receipt->abandon();s->data_receipt->detail="Очистка не подтверждена: время ожидания истекло";s->state.detail=s->data_receipt->detail;s->close();s->state.phase=BrowserPhase::error;return s->state;}
    if(s->state.phase==BrowserPhase::starting&&std::chrono::steady_clock::now()>s->startup_deadline){auto detail=s->state.detail;s->error("Запуск WebView2 не завершился за 60 секунд · "+detail);s->close();return s->state;}
    if(s->private_mode()&&s->state.phase==BrowserPhase::verifying)s->try_probe();
    if(s->private_mode()&&s->state.phase==BrowserPhase::verifying&&std::chrono::steady_clock::now()>s->probe_deadline){s->error("Локальный SOCKS-маршрут не подтверждён (nav "+std::string(s->probe_navigation_id?"yes":"no")+", response "+(s->probe_completed?"yes":"no")+", "+s->bridge.probe_diagnostics()+")");if(s->controller)s->controller->Close();s->bridge.stop();}
    if(s->private_mode()&&s->verified&&!s->bridge.alive()){s->verified=false;s->error("Локальный приватный шлюз отключён");if(s->controller)s->controller->Close();s->bridge.stop();}
    return s->state;
}
#else
std::optional<std::string> browser_runtime_version(){return {};}
struct NativeBrowser::Impl{BrowserSnapshot snapshot;};
NativeBrowser::NativeBrowser(HWND,UINT,HWND):p_(std::make_unique<Impl>()){}
NativeBrowser::~NativeBrowser()=default;
void NativeBrowser::start(const std::filesystem::path&,BrowserMode mode,unsigned short){p_->snapshot.mode=mode;p_->snapshot.phase=BrowserPhase::unavailable;p_->snapshot.detail="В этой сборке системный WebView2 не подключён";}
void NativeBrowser::navigate(std::string){}
void NativeBrowser::back(){}void NativeBrowser::forward(){}void NativeBrowser::reload(){}void NativeBrowser::stop_loading(){}
void NativeBrowser::resize(int,int){}void NativeBrowser::close()noexcept{p_->snapshot={};}
BrowserSnapshot NativeBrowser::snapshot(){return p_->snapshot;}
bool NativeBrowser::clear_browser_data(BrowserDataKind){return false;}
BrowserDataReceipt NativeBrowser::browser_data_receipt()const{return {BrowserDataPhase::refused,BrowserDataKind::disk_cache,0,"WebView2 API недоступен"};}
std::uint64_t NativeBrowser::ordinary_data_session()const noexcept{return 0;}
std::optional<BrowserPageSource> NativeBrowser::confirmed_page_source()const{return {};}
#endif
}
