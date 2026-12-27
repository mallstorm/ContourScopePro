#include "contour/media_win.hpp"
#include "contour/iptv.hpp"
#include <ole2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfmediaengine.h>
#include <mmdeviceapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <mutex>
#include <vector>
namespace contour {
namespace {
template<class T>void drop(T*& p){if(p){p->Release();p=nullptr;}}
struct Handle {HANDLE value=INVALID_HANDLE_VALUE;~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}};
struct Endpoint {std::mutex mutex;HWND owner{};UINT message{};};
class Notify final:public IMFMediaEngineNotify {
    std::atomic<ULONG> refs_{1};std::shared_ptr<Endpoint> endpoint_;std::uint64_t generation_;
public:
    Notify(std::shared_ptr<Endpoint> endpoint,std::uint64_t generation):endpoint_(std::move(endpoint)),generation_(generation){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** result)override{if(!result)return E_POINTER;*result=nullptr;if(iid==IID_IUnknown||iid==__uuidof(IMFMediaEngineNotify)){*result=static_cast<IMFMediaEngineNotify*>(this);AddRef();return S_OK;}return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs_;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs_;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE EventNotify(DWORD event,DWORD_PTR p1,DWORD)override{
        if(event==MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE){if(p1)SetEvent(reinterpret_cast<HANDLE>(p1));return S_OK;}
        // TIMEUPDATE is sampled by a 250 ms UI timer; avoid an unbounded callback queue.
        if(event!=MF_MEDIA_ENGINE_EVENT_TIMEUPDATE&&event!=MF_MEDIA_ENGINE_EVENT_PROGRESS){std::lock_guard lock(endpoint_->mutex);if(endpoint_->owner)PostMessageW(endpoint_->owner,endpoint_->message,static_cast<WPARAM>(generation_),static_cast<LPARAM>(event));}return S_OK;
    }
};
// A failed sink alone does not mean that the OS is missing an audio device.
// Prove the independent prerequisite using the Core Audio endpoint enumerator.
bool no_active_render_endpoint(){
    IMMDeviceEnumerator* devices=nullptr;IMMDeviceCollection* collection=nullptr;
    auto hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices));
    if(SUCCEEDED(hr))hr=devices->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&collection);
    UINT count=0;if(SUCCEEDED(hr))hr=collection->GetCount(&count);
    drop(collection);drop(devices);return SUCCEEDED(hr)&&count==0;
}
std::string hr_text(const char* operation,HRESULT hr){char code[24]{};std::snprintf(code,sizeof(code),"0x%08lX",static_cast<unsigned long>(hr));return std::string(operation)+": "+code;}
}
struct NativeMedia::Impl {
    std::shared_ptr<Endpoint> endpoint=std::make_shared<Endpoint>();
    std::chrono::steady_clock::time_point deadline{};bool pause_pending=false;
    HWND video{};MediaState state;bool audio_only=false;HMODULE platform{},media_dll{};bool started=false;
    decltype(&MFStartup) startup{};decltype(&MFShutdown) shutdown{};decltype(&MFCreateAttributes) attributes{};decltype(&MFCreateFile) create_file{};
    IMFMediaEngineEx* engine{};IMFByteStream* stream{};Notify* notify{};
    explicit Impl(HWND owner,UINT message,HWND surface):video(surface){endpoint->owner=owner;endpoint->message=message;}
    void reset(){deadline={};pause_pending=false;if(engine)engine->Shutdown();drop(engine);if(stream)stream->Close();drop(stream);drop(notify);}
    ~Impl(){ {std::lock_guard lock(endpoint->mutex);endpoint->owner=nullptr;}reset();if(started)shutdown();if(media_dll)FreeLibrary(media_dll);if(platform)FreeLibrary(platform);}
    bool error(const char* operation,HRESULT hr,bool unavailable=false){deadline={};pause_pending=false;if(engine)engine->Pause();state.phase=unavailable?MediaPhase::unavailable:MediaPhase::failed;state.error=hr_text(operation,hr);return false;}
    bool runtime(){
        if(started)return true;
        if(!platform)platform=LoadLibraryExW(L"mfplat.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!platform)return error("mfplat.dll",HRESULT_FROM_WIN32(GetLastError()),true);
        startup=reinterpret_cast<decltype(startup)>(GetProcAddress(platform,"MFStartup"));shutdown=reinterpret_cast<decltype(shutdown)>(GetProcAddress(platform,"MFShutdown"));attributes=reinterpret_cast<decltype(attributes)>(GetProcAddress(platform,"MFCreateAttributes"));create_file=reinterpret_cast<decltype(create_file)>(GetProcAddress(platform,"MFCreateFile"));
        if(!startup||!shutdown||!attributes||!create_file)return error("Media Foundation entry points",E_NOINTERFACE,true);
        auto hr=startup(MF_VERSION,MFSTARTUP_FULL);if(FAILED(hr))return error("MFStartup",hr,true);started=true;return true;
    }
    bool create_engine(){
        if(!runtime())return false;
        if(!media_dll)media_dll=LoadLibraryExW(L"mfmediaengine.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!media_dll)return error("mfmediaengine.dll",HRESULT_FROM_WIN32(GetLastError()),true);
        using GetClass=HRESULT(STDAPICALLTYPE*)(REFCLSID,REFIID,void**);
        auto get_class=reinterpret_cast<GetClass>(GetProcAddress(media_dll,"DllGetClassObject"));if(!get_class)return error("Media engine factory",E_NOINTERFACE,true);
        HMODULE pinned{};if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(get_class),&pinned))return error("Pin media engine lifetime",HRESULT_FROM_WIN32(GetLastError()));
        IClassFactory* com_factory=nullptr;auto hr=get_class(CLSID_MFMediaEngineClassFactory,IID_PPV_ARGS(&com_factory));if(FAILED(hr))return error("Media engine class",hr,true);
        IMFMediaEngineClassFactory* factory=nullptr;hr=com_factory->CreateInstance(nullptr,IID_PPV_ARGS(&factory));drop(com_factory);if(FAILED(hr))return error("Media engine factory",hr,true);
        IMFAttributes* config=nullptr;hr=attributes(&config,2);
        if(SUCCEEDED(hr)){notify=new Notify(endpoint,state.generation);hr=config->SetUnknown(MF_MEDIA_ENGINE_CALLBACK,notify);}
        if(SUCCEEDED(hr)&&!audio_only)hr=config->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND,reinterpret_cast<UINT64>(video));
        IMFMediaEngine* base=nullptr;if(SUCCEEDED(hr))hr=factory->CreateInstance(MF_MEDIA_ENGINE_DISABLE_LOCAL_PLUGINS|(audio_only?MF_MEDIA_ENGINE_AUDIOONLY:0),config,&base);
        drop(config);drop(factory);if(SUCCEEDED(hr))hr=base->QueryInterface(IID_PPV_ARGS(&engine));drop(base);
        if(FAILED(hr)){reset();return error("Create media engine",hr);}
        hr=engine->SetAutoPlay(FALSE);if(SUCCEEDED(hr))hr=engine->SetVolume(state.volume);
        if(FAILED(hr)){reset();return error("Configure media engine",hr);}return true;
    }
    bool open_url(const std::string& raw){
        reset();state.begin();state.remote=true;audio_only=false;
        std::string valid;try{valid=validate_stream_url(raw);}catch(const std::exception& e){state.phase=MediaPhase::failed;state.error=e.what();return false;}
        if(!create_engine())return false;
        // HTTP(S) only, selected explicitly by the user. Windows Media Foundation controls
        // network/codec handling. We never add custom headers, credentials or disable TLS validation.
        std::wstring address(valid.begin(),valid.end());BSTR url=SysAllocString(address.c_str());auto hr=url?engine->SetSource(url):E_OUTOFMEMORY;SysFreeString(url);
        if(FAILED(hr)){reset();return error("Open HTTP(S) media",hr);}deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);return true;
    }
    bool open(const std::filesystem::path& path){
        reset();state.begin();
        // Open only a regular local disk file. The validation handle denies write/delete
        // until MFCreateFile has opened the same final path, preventing replacement races.
        auto raw=path.wstring();
        if(raw.size()<3||!((raw[0]>=L'A'&&raw[0]<=L'Z')||(raw[0]>=L'a'&&raw[0]<=L'z'))||raw[1]!=L':'||(raw[2]!=L'\\'&&raw[2]!=L'/')||raw.find(L':',2)!=std::wstring::npos)return error("Absolute local file path required; no URL, UNC or alternate streams",E_INVALIDARG);
        auto root=raw.substr(0,3);root[2]=L'\\';auto kind=GetDriveTypeW(root.c_str());if(kind!=DRIVE_FIXED&&kind!=DRIVE_REMOVABLE&&kind!=DRIVE_CDROM)return error("Local drive required",E_INVALIDARG);
        Handle file;file.value=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(file.value==INVALID_HANDLE_VALUE)return error("Open local media",HRESULT_FROM_WIN32(GetLastError()));
        if(GetFileType(file.value)!=FILE_TYPE_DISK)return error("Regular disk file required",E_INVALIDARG);
        BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.value,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return error("Regular file required",E_INVALIDARG);
        std::vector<wchar_t> final_path(32768);auto n=GetFinalPathNameByHandleW(file.value,final_path.data(),static_cast<DWORD>(final_path.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(!n||n>=final_path.size())return error("Resolve media path",E_INVALIDARG);
        std::wstring local(final_path.data(),n);
        if(local.size()<7||local.substr(0,4)!=L"\\\\?\\"||local[5]!=L':'||local[6]!=L'\\')return error("Local drive path required (no UNC)",E_INVALIDARG);
        std::wstring drive=local.substr(4,3);auto type=GetDriveTypeW(drive.c_str());if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE&&type!=DRIVE_CDROM)return error("Local drive required",E_INVALIDARG);
        LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0)return error("Media size",E_INVALIDARG);
        std::vector<unsigned char> prefix(65536);DWORD read=0;if(!ReadFile(file.value,prefix.data(),static_cast<DWORD>(prefix.size()),&read,nullptr))return error("Read media header",HRESULT_FROM_WIN32(GetLastError()));prefix.resize(read);
        auto extension=std::filesystem::path(local).extension().wstring();for(auto& c:extension)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
        std::string ext(extension.begin(),extension.end());audio_only=ext==".wav"||ext==".mp3";
        try{(void)media_container(ext,prefix,static_cast<std::uint64_t>(size.QuadPart));}catch(const std::exception& e){state.phase=MediaPhase::failed;state.error=e.what();return false;}
        // A missing active render endpoint is an independently observable hardware prerequisite,
        // not an assumption made from a Media Foundation timeout. Check it after file validation.
        if(audio_only&&no_active_render_endpoint()){state.phase=MediaPhase::unavailable;state.error="Нет активного устройства воспроизведения Windows (Core Audio: 0)";return false;}
        if(!create_engine())return false;auto hr=S_OK;
        if(SUCCEEDED(hr))hr=create_file(MF_ACCESSMODE_READ,MF_OPENMODE_FAIL_IF_NOT_EXIST,MF_FILEFLAGS_NONE,local.c_str(),&stream);
        auto hint=L"file:///contour-local"+extension;BSTR url=SysAllocString(hint.c_str());if(!url)hr=E_OUTOFMEMORY;
        if(SUCCEEDED(hr))hr=engine->SetSourceFromByteStream(stream,url);SysFreeString(url);
        // SetSourceFromByteStream already opens the resource. Load() reloads the URL
        // hint (which intentionally does not designate a file) and can cause ERROR_FILE_NOT_FOUND.
        if(FAILED(hr)){reset();return error("Load local media",hr);}deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);return true;
    }
    void poll(){if(engine){if(deadline!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>deadline&&(state.phase==MediaPhase::opening||state.phase==MediaPhase::starting||state.phase==MediaPhase::seeking||pause_pending)){if(audio_only&&no_active_render_endpoint()){deadline={};pause_pending=false;engine->Pause();state.phase=MediaPhase::unavailable;state.error="Нет активного устройства воспроизведения Windows (Core Audio: 0)";return;}auto operation=std::string("Media operation timeout · ")+media_phase_name(state.phase)+(pause_pending?" · pause pending":"");error(operation.c_str(),HRESULT_FROM_WIN32(ERROR_TIMEOUT));return;}state.clock(engine->GetCurrentTime(),engine->GetDuration());state.has_audio=engine->HasAudio()!=FALSE;state.has_video=engine->HasVideo()!=FALSE;}}
};
NativeMedia::NativeMedia(HWND owner,UINT message,HWND video):impl_(std::make_unique<Impl>(owner,message,video)){}
NativeMedia::~NativeMedia()=default;
const MediaState& NativeMedia::state()const{return impl_->state;}
bool NativeMedia::open(const std::filesystem::path& path){return impl_->open(path);}
bool NativeMedia::open_url(const std::string& url){return impl_->open_url(url);}
void NativeMedia::close(){impl_->reset();impl_->state.close();InvalidateRect(impl_->video,nullptr,FALSE);}
bool NativeMedia::play(){auto& p=*impl_;if(!p.engine||!p.state.playable())return false;auto hr=S_OK;if(p.state.phase==MediaPhase::ended)hr=p.engine->SetCurrentTime(0);if(SUCCEEDED(hr))hr=p.engine->Play();if(FAILED(hr))return p.error("Play",hr);p.state.phase=MediaPhase::starting;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);return true;}
bool NativeMedia::pause(){auto& p=*impl_;if(!p.engine||(p.state.phase!=MediaPhase::playing&&p.state.phase!=MediaPhase::starting&&p.state.phase!=MediaPhase::seeking))return false;auto hr=p.engine->Pause();if(FAILED(hr))return p.error("Pause",hr);p.pause_pending=true;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);return true;}
bool NativeMedia::seek(double seconds){auto& p=*impl_;if(!p.engine||!p.state.playable()||p.state.duration<=0||!std::isfinite(seconds))return false;auto hr=p.engine->SetCurrentTime(std::clamp(seconds,0.0,p.state.duration));if(FAILED(hr))return p.error("Seek",hr);p.state.phase=MediaPhase::seeking;p.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);return true;}
bool NativeMedia::volume(double value){auto& p=*impl_;if(!std::isfinite(value))return false;value=std::clamp(value,0.0,1.0);if(p.engine){auto hr=p.engine->SetVolume(value);if(FAILED(hr))return p.error("Volume",hr);}p.state.volume=value;return true;}
void NativeMedia::poll(){impl_->poll();}
void NativeMedia::repaint(){auto& p=*impl_;if(p.engine&&p.state.has_video){RECT area{};GetClientRect(p.video,&area);MFARGB black{};p.engine->UpdateVideoStream(nullptr,&area,&black);}}
void NativeMedia::native_event(std::uint64_t source,DWORD event){
    auto& p=*impl_;if(source!=p.state.generation||!p.engine)return;
    switch(event){
    case MF_MEDIA_ENGINE_EVENT_CANPLAY:if(p.state.phase==MediaPhase::opening)p.deadline={};p.state.event(source,MediaEvent::ready);break;
    case MF_MEDIA_ENGINE_EVENT_PLAYING:if(!p.pause_pending)p.deadline={};p.state.event(source,MediaEvent::playing);break;
    case MF_MEDIA_ENGINE_EVENT_PAUSE:if(p.state.phase==MediaPhase::opening)break;p.pause_pending=false;p.deadline={};p.state.event(source,MediaEvent::paused);break;
    case MF_MEDIA_ENGINE_EVENT_SEEKING:if(p.state.phase==MediaPhase::opening)break;p.state.event(source,MediaEvent::seeking);break;
    case MF_MEDIA_ENGINE_EVENT_SEEKED:if(p.state.phase==MediaPhase::opening)break;p.pause_pending=false;p.deadline={};if(p.state.event(source,MediaEvent::seeked))p.state.phase=p.engine->IsPaused()?MediaPhase::paused:MediaPhase::playing;break;
    case MF_MEDIA_ENGINE_EVENT_ENDED:p.pause_pending=false;p.deadline={};p.state.event(source,MediaEvent::ended);break;
    case MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY:p.state.event(source,MediaEvent::first_frame);break;
    case MF_MEDIA_ENGINE_EVENT_ERROR:case MF_MEDIA_ENGINE_EVENT_STREAMRENDERINGERROR:{IMFMediaError* error=nullptr;auto hr=p.engine->GetError(&error);if(SUCCEEDED(hr)&&error)hr=error->GetExtendedErrorCode();drop(error);if(hr==MF_E_CANNOT_CREATE_SINK&&p.audio_only&&no_active_render_endpoint()){
            p.deadline={};p.pause_pending=false;p.state.phase=MediaPhase::unavailable;p.state.error="Нет активного устройства воспроизведения Windows (Core Audio: 0)";
        }else{
            p.state.event(source,MediaEvent::failed);p.state.error=hr_text("Media decoder",FAILED(hr)?hr:E_FAIL);
        }break;}
    default:break;
    }p.poll();
}
}
