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
        if(!web)return;BOOL back=FALSE,forward=FALSE;web->get_CanGoBack(&back);web->get_CanGoForward(&forward);state.can_back=back;state.can_forward=forward;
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
            if(!uri.value||!s->allow(uri.value)){args->put_Cancel(TRUE);s->state.detail="Навигация заблокирована правилами режима";s->post();}
            else if(s->private_mode()&&!s->verified&&parse_uri(uri.value).host==s->bridge.probe_host())args->get_NavigationId(&s->probe_navigation_id);
            else if(!s->private_mode()||s->verified){s->page_navigation_pending=true;s->pending_document=true;s->active_navigation_id=0;UINT64 navigation=0;if(SUCCEEDED(args->get_NavigationId(&navigation))&&navigation)s->active_navigation_id=navigation;if(!s->private_mode()){s->state.phase=BrowserPhase::loading;s->state.http_code=0;s->state.detail="Загрузка…";s->post();}}
            return S_OK;
        }).Get(),&token))){error("Не удалось подключить контроль навигации");return;}
        if(FAILED(web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([weak](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT{
            auto s=weak.lock();if(!s||s->closed)return S_OK;BOOL success=FALSE;args->get_IsSuccess(&success);int http=0;
            ComPtr<ICoreWebView2NavigationCompletedEventArgs2> args2;if(SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&args2))))args2->get_HttpStatusCode(&http);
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
            auto s=weak.lock();if(!s||s->closed||s->private_mode()||!s->state.completed_navigation||s->last_completed_http<200||s->last_completed_http>=400)return S_OK;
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
            if(FAILED(args->get_Request(&request))||!request||FAILED(request->get_Uri(&uri.value))||!uri.value||!s->allow_resource(uri.value)){
                ComPtr<ICoreWebView2WebResourceResponse> response;
                if(FAILED(s->environment->CreateWebResourceResponse(nullptr,403,L"Blocked",L"Content-Type: text/plain",&response))||!response)return E_ABORT;
                return args->put_Response(response.Get());
            }return S_OK;
        }).Get(),&token))){error("Не удалось подключить фильтр ресурсов");return;}
        configured=true;geometry();controller->put_IsVisible(TRUE);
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
        closed=true;configured=false;if(controller)controller->Close();web.Reset();controller.Reset();environment.Reset();bridge.stop();
        if(unique_profile&&!profile.empty()){std::error_code ec;std::filesystem::remove_all(profile,ec);} // only fresh app-owned private profile
    }
    ~Session(){close();}
};
}
struct NativeBrowser::Impl{
    HWND notify,surface;UINT message;std::shared_ptr<Session> session;BrowserSnapshot fallback;std::uint64_t generation=0;
    Impl(HWND n,UINT m,HWND s):notify(n),surface(s),message(m){}
};
NativeBrowser::NativeBrowser(HWND n,UINT m,HWND s):p_(std::make_unique<Impl>(n,m,s)){}
NativeBrowser::~NativeBrowser(){close();}
void NativeBrowser::start(const std::filesystem::path& data,BrowserMode mode,unsigned short upstream){
    close();p_->generation=++browser_session_sequence;auto state=std::make_shared<Session>();p_->session=state;state->notify=p_->notify;state->message=p_->message;state->surface=p_->surface;state->state.mode=mode;state->state.phase=BrowserPhase::starting;state->state.detail="Запуск встроенного браузера · создание среды WebView2…";state->startup_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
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
        }else{state->profile=data/L"BrowserWeb";std::filesystem::create_directories(state->profile);}
        if(FAILED(opts->put_AdditionalBrowserArguments(flags.c_str())))throw std::runtime_error("Параметры браузера отклонены");
        auto weak=std::weak_ptr<Session>(state);
        auto cb=Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([weak](HRESULT hr,ICoreWebView2Environment* env)->HRESULT{if(auto s=weak.lock())s->got_environment(hr,env);return S_OK;});
        auto starting_hr=CreateCoreWebView2EnvironmentWithOptions(nullptr,state->profile.c_str(),opts.Get(),cb.Get());if(FAILED(starting_hr))state->error("Не удалось начать создание среды WebView2 · HRESULT "+std::to_string(static_cast<unsigned long>(starting_hr)));
    }catch(const std::exception& e){state->error(e.what());}
    state->post();
}
void NativeBrowser::navigate(std::string url){if(p_->session)p_->session->navigate(std::move(url));}
void NativeBrowser::back(){if(auto s=p_->session;s&&s->web&&(!s->private_mode()||s->verified)){BOOL ok=FALSE;s->web->get_CanGoBack(&ok);if(ok){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=true;s->active_navigation_id=0;if(FAILED(s->web->GoBack()))s->history_traversal_pending=false;}}}
void NativeBrowser::forward(){if(auto s=p_->session;s&&s->web&&(!s->private_mode()||s->verified)){BOOL ok=FALSE;s->web->get_CanGoForward(&ok);if(ok){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=true;s->active_navigation_id=0;if(FAILED(s->web->GoForward()))s->history_traversal_pending=false;}}}
void NativeBrowser::reload(){if(auto s=p_->session;s&&s->web){s->page_navigation_pending=true;s->pending_document=false;s->history_traversal_pending=false;s->active_navigation_id=0;(void)s->web->Reload();}}
void NativeBrowser::stop_loading(){if(auto s=p_->session;s&&s->web){s->history_traversal_pending=false;s->web->Stop();}}
void NativeBrowser::resize(int width,int height){if(auto s=p_->session){s->width=width;s->height=height;s->geometry();}}
void NativeBrowser::close()noexcept{p_->generation=0;if(p_->session){p_->session->close();p_->session.reset();}p_->fallback={};}
std::optional<BrowserPageSource> NativeBrowser::confirmed_page_source()const{
    try{
        const auto s=p_->session;if(!s||s->closed||!s->configured||s->private_mode()||!s->web||s->page_navigation_pending||s->state.phase!=BrowserPhase::ready||!s->state.completed_navigation||s->state.http_code<200||s->state.http_code>=400||!p_->generation)return {};
        TaskString source;if(FAILED(s->web->get_Source(&source.value))||!source.value)return {};
        auto actual=text(source.value);const auto completed=Url::parse(s->last_completed_source),current=Url::parse(actual);
        if(completed.origin()!=current.origin())return {}; // cannot borrow another document's completed HTTP receipt
        const bool same_document=actual!=s->last_completed_source;
        return BrowserPageSource{BrowserMode::web,std::move(actual),p_->generation,s->state.completed_navigation,same_document};
    }catch(...){return {};}
}
std::optional<std::string> browser_runtime_version(){TaskString version;const auto hr=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version.value);if(FAILED(hr)||!version.value)return {};auto value=text(version.value);if(value.empty()||value.size()>100)return {};return value;}
BrowserSnapshot NativeBrowser::snapshot(){
    auto s=p_->session;if(!s)return p_->fallback;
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
std::optional<BrowserPageSource> NativeBrowser::confirmed_page_source()const{return {};}
#endif
}
