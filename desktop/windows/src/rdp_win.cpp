#include "contour/rdp_win.hpp"
#include "contour/platform.hpp"
#include <ole2.h>
#include <ocidl.h>
#include <oleauto.h>
#include <chrono>
#include <cstdio>
#include <atomic>
#ifdef _MSC_VER
// Windows' own mstscax type library (build-time only; runtime uses the OS control).
#import <mstscax.dll> raw_interfaces_only raw_native_types rename_namespace("ContourRdpAx")
namespace contour {
namespace{
using Clock=std::chrono::steady_clock;
template<class T>struct Com{T* p=nullptr;~Com(){reset();}void reset(){if(p){p->Release();p=nullptr;}}T** put(){reset();return &p;}T* operator->()const{return p;}explicit operator bool()const{return p!=nullptr;}};
struct Variant{VARIANT v{};Variant(){VariantInit(&v);}~Variant(){VariantClear(&v);}};
std::string error(const char* stage,HRESULT hr){char b[20]{};std::snprintf(b,sizeof(b),"0x%08lX",static_cast<unsigned long>(hr));return std::string(stage)+" · "+b;}
void check(HRESULT hr,const char* stage){if(FAILED(hr))throw std::runtime_error(error(stage,hr));}
std::string utf8_name(const wchar_t* name){return utf8(std::wstring(name));}
class Site final:public IOleClientSite,public IOleInPlaceSite,public IOleInPlaceFrame,public IOleControlSite{
    std::atomic<ULONG> refs_{1};HWND hwnd_;
public:
    explicit Site(HWND hwnd):hwnd_(hwnd){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(iid==IID_IUnknown||iid==IID_IOleClientSite)*out=static_cast<IOleClientSite*>(this);
        else if(iid==IID_IOleWindow||iid==IID_IOleInPlaceSite)*out=static_cast<IOleInPlaceSite*>(this);
        else if(iid==IID_IOleInPlaceUIWindow||iid==IID_IOleInPlaceFrame)*out=static_cast<IOleInPlaceFrame*>(this);
        else if(iid==IID_IOleControlSite)*out=static_cast<IOleControlSite*>(this);
        else return E_NOINTERFACE;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs_;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs_;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE SaveObject()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetMoniker(DWORD,DWORD,IMoniker** p)override{if(p)*p=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetContainer(IOleContainer** p)override{if(p)*p=nullptr;return E_NOINTERFACE;}
    HRESULT STDMETHODCALLTYPE ShowObject()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnShowWindow(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE RequestNewObjectLayout()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetWindow(HWND* h)override{if(!h)return E_POINTER;*h=hwnd_;return S_OK;}
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CanInPlaceActivate()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnInPlaceActivate()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnUIActivate()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetWindowContext(IOleInPlaceFrame** frame,IOleInPlaceUIWindow** doc,LPRECT pos,LPRECT clip,LPOLEINPLACEFRAMEINFO info)override{
        if(!frame||!doc||!pos||!clip||!info)return E_POINTER;
        *frame=static_cast<IOleInPlaceFrame*>(this);AddRef();*doc=nullptr;GetClientRect(hwnd_,pos);*clip=*pos;
        info->cb=sizeof(*info);info->fMDIApp=FALSE;info->hwndFrame=GetAncestor(hwnd_,GA_ROOT);info->haccel=nullptr;info->cAccelEntries=0;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Scroll(SIZE)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE OnUIDeactivate(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE OnInPlaceDeactivate()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE DiscardUndoState()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE DeactivateAndUndo()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE OnPosRectChange(LPCRECT)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetBorder(LPRECT rect)override{if(rect)GetClientRect(hwnd_,rect);return S_OK;}
    HRESULT STDMETHODCALLTYPE RequestBorderSpace(LPCBORDERWIDTHS)override{return INPLACE_E_NOTOOLSPACE;}
    HRESULT STDMETHODCALLTYPE SetBorderSpace(LPCBORDERWIDTHS)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetActiveObject(IOleInPlaceActiveObject*,LPCOLESTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE InsertMenus(HMENU,LPOLEMENUGROUPWIDTHS)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetMenu(HMENU,HOLEMENU,HWND)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE RemoveMenus(HMENU)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetStatusText(LPCOLESTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE EnableModeless(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(LPMSG,WORD)override{return S_FALSE;}
    HRESULT STDMETHODCALLTYPE OnControlInfoChanged()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE LockInPlaceActive(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetExtendedControl(IDispatch** p)override{if(p)*p=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE TransformCoords(POINTL*,POINTF*,DWORD)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(LPMSG,DWORD)override{return S_FALSE;}
    HRESULT STDMETHODCALLTYPE OnFocus(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE ShowPropertyFrame()override{return E_NOTIMPL;}
};
DISPID id(IDispatch* obj,const wchar_t* name){
    LPOLESTR names[]={const_cast<LPOLESTR>(name)};DISPID out=DISPID_UNKNOWN;auto hr=obj->GetIDsOfNames(IID_NULL,names,1,LOCALE_USER_DEFAULT,&out);
    if(FAILED(hr))throw std::runtime_error("RDP: свойство недоступно: "+utf8_name(name));return out;
}
void put(IDispatch* obj,const wchar_t* name,VARIANT& value){
    DISPID named=DISPID_PROPERTYPUT;DISPPARAMS args{&value,&named,1,1};auto hr=obj->Invoke(id(obj,name),IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_PROPERTYPUT,&args,nullptr,nullptr,nullptr);
    if(FAILED(hr))throw std::runtime_error("RDP: не удалось применить "+utf8_name(name)+" · "+error("HRESULT",hr));
}
void get(IDispatch* obj,const wchar_t* name,Variant& value){
    DISPPARAMS none{};check(obj->Invoke(id(obj,name),IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_PROPERTYGET,&none,&value.v,nullptr,nullptr),"RDP property");
}
long number(IDispatch* obj,const wchar_t* name){
    Variant v,converted;get(obj,name,v);check(VariantChangeType(&converted.v,&v.v,0,VT_I4),"RDP property type");return converted.v.lVal;
}
void set_int(IDispatch* obj,const wchar_t* name,long val){Variant v;v.v.vt=VT_I4;v.v.lVal=val;put(obj,name,v.v);if(number(obj,name)!=val)throw std::runtime_error("RDP: настройка не подтверждена: "+utf8_name(name));}
void set_bool(IDispatch* obj,const wchar_t* name,bool value){Variant v;v.v.vt=VT_BOOL;v.v.boolVal=value?VARIANT_TRUE:VARIANT_FALSE;put(obj,name,v.v);Variant out,b;get(obj,name,out);check(VariantChangeType(&b.v,&out.v,0,VT_BOOL),"RDP bool type");if((b.v.boolVal!=VARIANT_FALSE)!=value)throw std::runtime_error("RDP: настройка не подтверждена: "+utf8_name(name));}
void set_string(IDispatch* obj,const wchar_t* name,const std::string& value){Variant v;v.v.vt=VT_BSTR;auto w=wide(value);v.v.bstrVal=SysAllocStringLen(w.data(),static_cast<UINT>(w.size()));if(!v.v.bstrVal&&!w.empty())throw std::bad_alloc();put(obj,name,v.v);}
void object(IDispatch* obj,const wchar_t* name,Com<IDispatch>& out){Variant v;get(obj,name,v);if(v.v.vt==VT_DISPATCH&&v.v.pdispVal){out.p=v.v.pdispVal;out.p->AddRef();}else if(v.v.vt==VT_UNKNOWN&&v.v.punkVal)check(v.v.punkVal->QueryInterface(IID_PPV_ARGS(out.put())),"RDP settings interface");else throw std::runtime_error("RDP: отсутствует интерфейс настроек");}
void call(IDispatch* obj,const wchar_t* name){DISPPARAMS none{};check(obj->Invoke(id(obj,name),IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_METHOD,&none,nullptr,nullptr,nullptr),"RDP method");}
}
struct NativeRdp::Impl{
    HWND hwnd{};bool ole=false;Site* site=nullptr;Com<IOleObject> obj;Com<IOleInPlaceObject> inplace;Com<IDispatch> client,adv;
    Com<ILockBytes> lockbytes;Com<IStorage> storage;
    RdpState state;Clock::time_point deadline{},started{};bool seen_connecting=false;
    explicit Impl(HWND parent):hwnd(parent){
        if(!IsWindow(hwnd))throw std::invalid_argument("RDP: контейнер недоступен");
        check(OleInitialize(nullptr),"RDP OLE initialization");ole=true;
    }
    ~Impl(){close();if(ole)OleUninitialize();}
    void close()noexcept{
        if(client)try{if(number(client.p,L"Connected")!=0)call(client.p,L"Disconnect");}catch(...){}
        if(inplace){inplace->UIDeactivate();inplace->InPlaceDeactivate();}inplace.reset();adv.reset();client.reset();
        if(obj){obj->Close(OLECLOSE_NOSAVE);obj->SetClientSite(nullptr);}obj.reset();storage.reset();lockbytes.reset();
        if(site){site->Release();site=nullptr;}
        state={};deadline={};started={};seen_connecting=false;
    }
    void create(){
        close();constexpr CLSID clsid{0xa0c63c30,0xf08d,0x4ab4,{0x90,0x7c,0x34,0x90,0x5d,0x77,0x0c,0x7d}};
        auto hr=CoCreateInstance(clsid,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(obj.put()));
        if(hr==REGDB_E_CLASSNOTREG||hr==HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND))throw RdpUnavailable("Встроенный RDP ActiveX Windows не установлен");
        check(hr,"RDP ActiveX");
        site=new Site(hwnd);check(obj->SetClientSite(site),"RDP ClientSite");
        Com<IPersistStreamInit> stream;
        if(SUCCEEDED(obj->QueryInterface(IID_PPV_ARGS(stream.put()))))check(stream->InitNew(),"RDP InitNew");
        else{Com<IPersistStorage> persist;check(obj->QueryInterface(IID_PPV_ARGS(persist.put())),"RDP persistence");
            check(CreateILockBytesOnHGlobal(nullptr,TRUE,lockbytes.put()),"RDP memory storage");check(StgCreateDocfileOnILockBytes(lockbytes.p,STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE,0,storage.put()),"RDP memory document");check(persist->InitNew(storage.p),"RDP InitNew storage");}
        check(OleSetContainedObject(obj.p,TRUE),"RDP containment");check(obj->QueryInterface(IID_PPV_ARGS(client.put())),"RDP dispatch");
        object(client.p,L"AdvancedSettings9",adv);
        // Fail closed if the OS control cannot enforce security and redirection policy.
        set_int(adv.p,L"AuthenticationLevel",1);set_bool(adv.p,L"EnableCredSspSupport",true);set_bool(adv.p,L"NegotiateSecurityLayer",true);
        for(auto property:{L"RedirectClipboard",L"RedirectDrives",L"RedirectPrinters",L"RedirectPorts",L"RedirectSmartCards",L"RedirectDevices",L"RedirectPOSDevices",L"AudioCaptureRedirectionMode",L"EnableAutoReconnect"})set_bool(adv.p,property,false);
        set_int(adv.p,L"BitmapPersistence",0);set_int(adv.p,L"AudioRedirectionMode",2);set_bool(adv.p,L"SmartSizing",true);
        // Native credential dialog only; the application does not receive/store the password.
        Com<ContourRdpAx::IMsRdpClientNonScriptable5> secure;check(obj->QueryInterface(__uuidof(ContourRdpAx::IMsRdpClientNonScriptable5),reinterpret_cast<void**>(secure.put())),"RDP native credential policy");
        check(secure->put_AllowCredentialSaving(VARIANT_FALSE),"RDP no credential saving");check(secure->put_PromptForCredsOnClient(VARIANT_TRUE),"RDP prompt");check(secure->put_AllowPromptingForCredentials(VARIANT_TRUE),"RDP allow prompt");
        VARIANT_BOOL save=VARIANT_TRUE,prompt=VARIANT_FALSE,allow=VARIANT_FALSE;check(secure->get_AllowCredentialSaving(&save),"RDP verify credential saving");check(secure->get_PromptForCredsOnClient(&prompt),"RDP verify prompt");check(secure->get_AllowPromptingForCredentials(&allow),"RDP verify allow prompt");
        if(save!=VARIANT_FALSE||prompt==VARIANT_FALSE||allow==VARIANT_FALSE)throw std::runtime_error("RDP: политика учётных данных не подтверждена");
        Com<IDispatch> transport;object(client.p,L"TransportSettings",transport);set_int(transport.p,L"GatewayUsageMethod",0);
        RECT rect{};GetClientRect(hwnd,&rect);check(obj->DoVerb(OLEIVERB_INPLACEACTIVATE,nullptr,site,0,hwnd,&rect),"RDP embedded activation");
        check(obj->QueryInterface(IID_PPV_ARGS(inplace.put())),"RDP InPlaceObject");check(inplace->SetObjectRects(&rect,&rect),"RDP embedded size");
    }
    void prepare(const RdpEndpoint& endpoint){
        auto ep=rdp_endpoint(endpoint.host,std::to_string(endpoint.port),endpoint.username,endpoint.width,endpoint.height);
        try{create();set_string(client.p,L"Server",ep.host);set_string(client.p,L"UserName",ep.username);set_int(adv.p,L"RDPPort",ep.port);
            set_int(client.p,L"DesktopWidth",ep.width);set_int(client.p,L"DesktopHeight",ep.height);set_int(client.p,L"ColorDepth",24);set_bool(client.p,L"FullScreen",false);
            state={RdpPhase::ready,"Встроенный RDP готов · CredSSP включён, строгая проверка сервера, перенаправления отключены. Сеть не тронута."};
        }catch(...){close();throw;}
    }
    void connect(){
        if(state.phase!=RdpPhase::ready||!client)throw std::runtime_error("RDP: сначала подготовьте подключение");
        try{call(client.p,L"Connect");state={RdpPhase::connecting,"Подключение · Windows может запросить учётные данные"};started=Clock::now();deadline=started+std::chrono::seconds(90);seen_connecting=false;}
        catch(...){close();throw;}
    }
    RdpState poll(){
        if(!client||state.phase==RdpPhase::off||state.phase==RdpPhase::ready||state.phase==RdpPhase::failed)return state;
        long n=number(client.p,L"Connected");
        if(n==1){state={RdpPhase::connected,"RDP-соединение подтверждено контролом · вход на удалённом экране"};return state;}
        if(n==2&&Clock::now()<deadline){seen_connecting=true;return state;}
        if(n==0&&state.phase==RdpPhase::connecting&&!seen_connecting&&Clock::now()-started<std::chrono::seconds(5))return state; // allow asynchronous startup
        long reason=0;try{reason=number(client.p,L"ExtendedDisconnectReason");}catch(...){}
        close();state={RdpPhase::failed,"RDP отключён или не установлен · код "+std::to_string(reason)};return state;
    }
    void resize(){if(inplace){RECT rect{};GetClientRect(hwnd,&rect);check(inplace->SetObjectRects(&rect,&rect),"RDP resize");}}
};
NativeRdp::NativeRdp(HWND hwnd):impl_(std::make_unique<Impl>(hwnd)){}
NativeRdp::~NativeRdp()=default;
void NativeRdp::prepare(const RdpEndpoint& e){impl_->prepare(e);}
void NativeRdp::connect(){impl_->connect();}
RdpState NativeRdp::poll(){return impl_->poll();}
void NativeRdp::resize(){impl_->resize();}
void NativeRdp::stop()noexcept{if(impl_)impl_->close();}
}

#else
namespace contour {
struct NativeRdp::Impl {};
NativeRdp::NativeRdp(HWND){throw RdpUnavailable("RDP ActiveX требует Windows SDK/MSVC для импорта системного интерфейса");}
NativeRdp::~NativeRdp()=default;
void NativeRdp::prepare(const RdpEndpoint&){throw RdpUnavailable("RDP ActiveX недоступен");}
void NativeRdp::connect(){throw RdpUnavailable("RDP ActiveX недоступен");}
RdpState NativeRdp::poll(){return{RdpPhase::failed,"RDP ActiveX недоступен"};}
void NativeRdp::resize(){}
void NativeRdp::stop()noexcept{}
}
#endif
