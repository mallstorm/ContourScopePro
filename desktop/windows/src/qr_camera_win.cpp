#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include "contour/qr_camera_win.hpp"
#include "qr_camera_callback.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace contour {
namespace {
using namespace std::chrono_literals;
constexpr unsigned max_width=1280,max_height=720;
constexpr size_t max_buffer=16*1024*1024,max_devices=64;
void stopped(std::stop_token stop){if(stop.stop_requested())throw std::runtime_error("Распознавание отменено");}
void require(HRESULT hr,const char* note){if(FAILED(hr))throw std::runtime_error(note);}
void wipe(std::vector<std::uint8_t>& p)noexcept{if(!p.empty())SecureZeroMemory(p.data(),p.size());}
struct ResultGuard{QrScanResult& result;bool release=false;~ResultGuard(){if(!release)clear_qr_result(result);}};
template<class T>struct Com {
    T* p=nullptr;
    Com()=default;explicit Com(T* adopt):p(adopt){}
    Com(const Com&)=delete;Com& operator=(const Com&)=delete;
    Com(Com&& other)noexcept:p(std::exchange(other.p,nullptr)){}
    Com& operator=(Com&& other)noexcept{if(this!=&other){reset();p=std::exchange(other.p,nullptr);}return *this;}
    ~Com(){reset();}
    void reset()noexcept{if(p){p->Release();p=nullptr;}}
    T** put(){reset();return &p;}
    T* operator->()const{return p;}
};
struct Apartment{
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    Apartment(){if(FAILED(hr))throw std::runtime_error("Локальная камера: требуется отдельный рабочий поток Windows");}
    ~Apartment(){CoUninitialize();}
};
struct Module{
    HMODULE value=nullptr;
    explicit Module(const wchar_t* name):value(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)){if(!value)throw std::runtime_error("Локальная камера: Media Foundation недоступна");}
    ~Module(){FreeLibrary(value);}
    template<class T>T proc(const char* name){auto fn=GetProcAddress(value,name);if(!fn)throw std::runtime_error("Локальная камера: Media Foundation неполная");return reinterpret_cast<T>(fn);}
};
struct Mf {
    Apartment apartment;
    Module plat{L"mfplat.dll"},source{L"mf.dll"},readwrite{L"mfreadwrite.dll"};
    decltype(&MFStartup) startup=plat.proc<decltype(startup)>("MFStartup");
    decltype(&MFShutdown) shutdown=plat.proc<decltype(shutdown)>("MFShutdown");
    decltype(&MFCreateAttributes) attrs=plat.proc<decltype(attrs)>("MFCreateAttributes");
    decltype(&MFCreateMediaType) type=plat.proc<decltype(type)>("MFCreateMediaType");
    decltype(&MFEnumDeviceSources) devices=source.proc<decltype(devices)>("MFEnumDeviceSources");
    decltype(&MFCreateSourceReaderFromMediaSource) reader=readwrite.proc<decltype(reader)>("MFCreateSourceReaderFromMediaSource");
    Mf(){require(startup(MF_VERSION,MFSTARTUP_FULL),"Локальная камера: Media Foundation не запущена");}
    ~Mf(){shutdown();}
};
struct Activations{
    IMFActivate** items=nullptr;UINT32 count=0;
    ~Activations(){if(items){for(UINT32 i=0;i<count;++i)if(items[i])items[i]->Release();CoTaskMemFree(items);}}
};
std::wstring value(IMFAttributes* attributes,REFGUID key){
    WCHAR* raw=nullptr;UINT32 size=0;
    const auto hr=attributes->GetAllocatedString(key,&raw,&size);
    struct Free{WCHAR* p;UINT32 size;~Free(){if(p&&size&&size<=4096)SecureZeroMemory(p,static_cast<size_t>(size)*sizeof(wchar_t));CoTaskMemFree(p);}} free{raw,size};
    if(FAILED(hr)||!raw||!size||size>4096)return {};
    std::wstring out(raw,size);
    if(out.find(L'\0')!=std::wstring::npos){wipe_qr_device_text(out);return {};}
    return out;
}
void enumerate(Mf& mf,Activations& entries,std::stop_token stop){
    stopped(stop);Com<IMFAttributes> attributes;
    require(mf.attrs(attributes.put(),1),"Локальная камера: атрибуты недоступны");
    require(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID),"Локальная камера: недоступно видео");
    require(mf.devices(attributes.p,&entries.items,&entries.count),"Локальная камера: устройства не найдены или доступ запрещён");
    stopped(stop);
    if(entries.count>max_devices||(!entries.items&&entries.count))throw std::runtime_error("Локальная камера: не удалось безопасно перечислить устройства");
}
void dimensions(unsigned w,unsigned h){if(!w||!h||w>max_width||h>max_height)throw std::runtime_error("Локальная камера: поддерживается до 1280×720");}
size_t pitch(long s,unsigned w,unsigned h){
    dimensions(w,h);
    if(!s||s==std::numeric_limits<long>::min())throw std::runtime_error("Локальная камера: неизвестный шаг строки");
    const auto p=static_cast<size_t>(s<0?-s:s);
    if(p<static_cast<size_t>(w)*4||p>max_buffer/h)throw std::runtime_error("Локальная камера: неверный шаг строки");
    return p;
}
QrCameraFrame pixels(const BYTE* start,DWORD length,const BYTE* first,long stride,unsigned w,unsigned h,std::stop_token stop){
    const auto p=pitch(stride,w,h);const auto width_bytes=static_cast<size_t>(w)*4;
    if(!start||!first||!length||length>max_buffer)throw std::runtime_error("Локальная камера: неверный буфер");
    // Check integer address bounds before any pointer arithmetic (including negative stride).
    auto base=reinterpret_cast<std::uintptr_t>(start),top=reinterpret_cast<std::uintptr_t>(first);
    if(top<base||top-base>length)throw std::runtime_error("Локальная камера: неверное начало кадра");
    const auto off=static_cast<size_t>(top-base),span=p*(h-1);
    if(stride<0){if(off<span||width_bytes>length-off)throw std::runtime_error("Локальная камера: короткий перевёрнутый кадр");}
    else if(span>length-off||width_bytes>length-off-span)throw std::runtime_error("Локальная камера: короткий кадр");
    QrCameraFrame frame;frame.width=w;frame.height=h;frame.luminance.resize(static_cast<size_t>(w)*h);
    for(unsigned y=0;y<h;++y){stopped(stop);const auto row_offset=stride<0?off-p*y:off+p*y;const auto* row=start+row_offset;
        for(unsigned x=0;x<w;++x){const auto* c=row+x*4;frame.luminance[static_cast<size_t>(y)*w+x]=static_cast<std::uint8_t>((306u*c[2]+601u*c[1]+117u*c[0]+512u)>>10);}}
    stopped(stop);return frame;
}
using qr_camera_detail::Callback;
struct SourceSession{
    IMFActivate* activation=nullptr;Com<IMFMediaSource> source;Com<IMFSourceReader> reader;Com<Callback> callback;
    ~SourceSession(){
        // Disarm before Flush/Shutdown. Reader owns a COM reference until release;
        // late callbacks only see the dead session, never the worker/UI stack.
        if(callback.p)callback->disarm();
        if(reader.p&&SUCCEEDED(reader->Flush(MF_SOURCE_READER_ALL_STREAMS))&&callback.p)callback->wait_flush();
        reader.reset();if(source.p)source->Shutdown();source.reset();if(activation)activation->ShutdownObject();callback.reset();
    }
};
struct Format{unsigned width=0,height=0;long stride=0;};
Format output_format(IMFSourceReader* reader){
    Com<IMFMediaType> actual;require(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,actual.put()),"Локальная камера: формат не определён");
    GUID subtype{};require(actual->GetGUID(MF_MT_SUBTYPE,&subtype),"Локальная камера: формат не определён");
    if(subtype!=MFVideoFormat_RGB32)throw std::runtime_error("Локальная камера: RGB32 недоступен");
    UINT32 w=0,h=0,stride=0;require(MFGetAttributeSize(actual.p,MF_MT_FRAME_SIZE,&w,&h),"Локальная камера: размер не определён");dimensions(w,h);
    // A 2D buffer can supply its own checked stride. Contiguous fallback requires explicit stride.
    const auto hr=actual->GetUINT32(MF_MT_DEFAULT_STRIDE,&stride);return {w,h,SUCCEEDED(hr)?static_cast<long>(stride):0};
}
void negotiate(Mf& mf,IMFSourceReader* reader,std::stop_token stop){
    // Select one actual <=720p native mode; never request audio or a larger frame.
    std::optional<std::pair<unsigned,unsigned>> selected;DWORD chosen=0;
    for(DWORD n=0;n<128;++n){stopped(stop);Com<IMFMediaType> native;auto hr=reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,n,native.put());if(hr==MF_E_NO_MORE_TYPES)break;if(FAILED(hr))continue;
        UINT32 w=0,h=0;if(FAILED(MFGetAttributeSize(native.p,MF_MT_FRAME_SIZE,&w,&h))||!w||!h||w>max_width||h>max_height)continue;
        // Prefer >=480p if available, otherwise best bounded mode.
        if(!selected||static_cast<std::uint64_t>(w)*h>static_cast<std::uint64_t>(selected->first)*selected->second){selected=std::pair<unsigned,unsigned>{w,h};chosen=n;}
    }
    if(!selected)throw std::runtime_error("Локальная камера: нет поддерживаемого формата до 1280×720");
    Com<IMFMediaType> native;require(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,chosen,native.put()),"Локальная камера: формат недоступен");
    require(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,native.p),"Локальная камера: формат камеры не принят");
    Com<IMFMediaType> output;require(mf.type(output.put()),"Локальная камера: формат недоступен");
    require(output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Локальная камера: формат недоступен");
    require(output->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32),"Локальная камера: RGB32 недоступен");
    require(MFSetAttributeSize(output.p,MF_MT_FRAME_SIZE,selected->first,selected->second),"Локальная камера: размер недоступен");
    require(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,output.p),"Локальная камера: преобразование RGB32 недоступно");
}
}
void wipe_qr_device_text(std::wstring& value)noexcept{if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(wchar_t));value.clear();}
QrCameraDevice::QrCameraDevice(std::wstring_view device,std::wstring_view title){try{id.assign(device);label.assign(title);}catch(...){wipe_qr_device_text(id);wipe_qr_device_text(label);throw;}}
QrCameraDevice::~QrCameraDevice(){wipe_qr_device_text(id);wipe_qr_device_text(label);}
QrCameraDevice::QrCameraDevice(const QrCameraDevice& other):QrCameraDevice(other.id,other.label){}
QrCameraDevice& QrCameraDevice::operator=(const QrCameraDevice& other){if(this!=&other){QrCameraDevice copy(other);*this=std::move(copy);}return *this;}
QrCameraDevice& QrCameraDevice::operator=(QrCameraDevice&& other)noexcept{if(this!=&other){wipe_qr_device_text(id);wipe_qr_device_text(label);id=std::move(other.id);label=std::move(other.label);}return *this;}
QrCameraFrame::~QrCameraFrame(){wipe(luminance);}
QrCameraFrame& QrCameraFrame::operator=(QrCameraFrame&& other)noexcept{if(this!=&other){wipe(luminance);width=other.width;height=other.height;luminance=std::move(other.luminance);}return *this;}
QrCameraFrame qr_camera_detail::rgb32_frame(IMFSample* sample,unsigned w,unsigned h,long stride,std::stop_token stop){
    stopped(stop);dimensions(w,h);if(!sample)throw std::runtime_error("Локальная камера: кадр отсутствует");
    DWORD count=0;require(sample->GetBufferCount(&count),"Локальная камера: буфер недоступен");if(count!=1)throw std::runtime_error("Локальная камера: ожидается один буфер RGB32");
    Com<IMFMediaBuffer> buffer;require(sample->GetBufferByIndex(0,buffer.put()),"Локальная камера: буфер недоступен");
    Com<IMF2DBuffer2> two;
    if(SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(two.put())))&&two.p){
        BYTE* first=nullptr,*base=nullptr;LONG actual=0;DWORD length=0;
        require(two->Lock2DSize(MF2DBuffer_LockFlags_Read,&first,&actual,&base,&length),"Локальная камера: буфер 2D недоступен");
        struct Unlock{IMF2DBuffer2* p;~Unlock(){p->Unlock2D();}} unlock{two.p};
        return pixels(base,length,first,actual,w,h,stop);
    }
    BYTE* base=nullptr;DWORD capacity=0,length=0;
    require(buffer->Lock(&base,&capacity,&length),"Локальная камера: буфер недоступен");
    struct Unlock{IMFMediaBuffer* p;~Unlock(){p->Unlock();}} unlock{buffer.p};
    const auto p=pitch(stride,w,h);if(!base||length>capacity||length>max_buffer||p*(h-1)>length)throw std::runtime_error("Локальная камера: короткий кадр");
    return pixels(base,length,base+(stride<0?p*(h-1):0),stride,w,h,stop);
}
QrScanResult qr_camera_detail::scan_frames(const NextFrame& next,std::stop_token stop,const QrCameraPreview& preview,std::chrono::milliseconds duration){
    stopped(stop);if(!next||duration<=0ms||duration>60s)throw std::runtime_error("Локальная камера: недопустимый сеанс");
    const auto deadline=std::chrono::steady_clock::now()+duration;
    while(std::chrono::steady_clock::now()<deadline){stopped(stop);auto frame=next(stop);stopped(stop);if(!frame)break;dimensions(frame->width,frame->height);
        if(frame->luminance.size()!=static_cast<size_t>(frame->width)*frame->height)throw std::runtime_error("Локальная камера: неверный кадр");
        if(std::chrono::steady_clock::now()>=deadline)break;
        if(preview){preview(*frame);stopped(stop);}
        auto result=decode_qr_luminance(frame->luminance,frame->width,frame->height,stop);ResultGuard guard{result};
        stopped(stop);if(!result.hits.empty()){
            for(size_t n=1;n<result.hits.size();++n){auto& text=result.hits[n].text;if(!text.empty())SecureZeroMemory(text.data(),text.size());}
            result.hits.resize(1);guard.release=true;return result;
        }
        // At most four acquisitions/decodes per second; no queued backlog.
        for(auto until=std::min(deadline,std::chrono::steady_clock::now()+250ms);std::chrono::steady_clock::now()<until;){stopped(stop);std::this_thread::sleep_for(25ms);}
    }
    stopped(stop);return {};
}
std::vector<QrCameraDevice> list_qr_cameras(std::stop_token stop){
    stopped(stop);Mf mf;Activations entries;enumerate(mf,entries,stop);std::vector<QrCameraDevice> devices;
    for(UINT32 n=0;n<entries.count;++n){stopped(stop);if(!entries.items[n])continue;auto id=value(entries.items[n],MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);auto name=value(entries.items[n],MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
        struct Clear{std::wstring& id;std::wstring& name;~Clear(){wipe_qr_device_text(id);wipe_qr_device_text(name);}} clear{id,name};
        if(id.empty())continue;if(std::any_of(devices.begin(),devices.end(),[&](const auto& d){return d.id==id;}))throw std::runtime_error("Локальная камера: неоднозначное устройство");
        devices.emplace_back(id,name.empty()?std::wstring_view(L"Видеоустройство Windows"):std::wstring_view(name));
    }
    stopped(stop);return devices;
}
QrScanResult scan_qr_camera(const std::wstring& selected,std::stop_token stop,const QrCameraPreview& preview){
    stopped(stop);if(!stop.stop_possible()||selected.empty()||selected.size()>4096||selected.find(L'\0')!=std::wstring::npos)throw std::runtime_error("Сначала явно выберите локальную камеру");
    QrScanResult result;ResultGuard guard{result};
    {
        Mf mf;Activations entries;enumerate(mf,entries,stop);IMFActivate* chosen=nullptr;
        for(UINT32 n=0;n<entries.count;++n){stopped(stop);if(!entries.items[n])continue;auto id=value(entries.items[n],MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);struct Clear{std::wstring& id;~Clear(){wipe_qr_device_text(id);}} clear{id};if(id==selected){if(chosen)throw std::runtime_error("Локальная камера: неоднозначное устройство");chosen=entries.items[n];}}
        if(!chosen)throw std::runtime_error("Выбранная локальная камера отсутствует");
        stopped(stop);SourceSession session;session.activation=chosen;
        require(chosen->ActivateObject(IID_PPV_ARGS(session.source.put())),"Локальная камера: доступ запрещён, занята или недоступна");
        stopped(stop);session.callback=Com<Callback>(new Callback(stop));
        Com<IMFAttributes> attributes;require(mf.attrs(attributes.put(),4),"Локальная камера: атрибуты недоступны");
        require(attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK,session.callback.p),"Локальная камера: асинхронное чтение недоступно");
        require(attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN,TRUE),"Локальная камера: управляемое завершение недоступно");
        require(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE),"Локальная камера: преобразование недоступно");
        require(mf.reader(session.source.p,attributes.p,session.reader.put()),"Локальная камера: невозможно открыть видеопоток");
        require(session.reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE),"Локальная камера: не удалось отключить звуковые потоки");
        require(session.reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE),"Локальная камера: видеопоток отсутствует");
        negotiate(mf,session.reader.p,stop);auto format=output_format(session.reader.p);
        result=qr_camera_detail::scan_frames([&](std::stop_token token)->std::optional<QrCameraFrame>{
            for(unsigned tick=0;tick<4;++tick){
                stopped(token);session.callback->arm();
                require(session.reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,nullptr,nullptr,nullptr),"Локальная камера: чтение кадра недоступно");
                auto packet=session.callback->wait(token);stopped(token);require(packet.status,"Локальная камера: чтение кадра завершилось ошибкой");
                if(packet.flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_ENDOFSTREAM|MF_SOURCE_READERF_NEWSTREAM|MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))throw std::runtime_error("Локальная камера: видеопоток прерван или формат изменился");
                if(!packet.sample.p){if(packet.flags&MF_SOURCE_READERF_STREAMTICK)continue;throw std::runtime_error("Локальная камера: кадр отсутствует");}
                return qr_camera_detail::rgb32_frame(packet.sample.p,format.width,format.height,format.stride,token);
            }
            throw std::runtime_error("Локальная камера: видеокадры не получены");
        },stop,preview);
    }
    // A cancellation while the native device flushes/shuts down cannot deliver a result.
    stopped(stop);guard.release=true;return result;
}
}
