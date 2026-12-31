#include "contour/h264_decoder_win.hpp"
#include "contour/h264_sps.hpp"
#include <windows.h>
#include <ole2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
namespace contour {
namespace {
template<class T>struct Com{
    T* p=nullptr;Com()=default;~Com(){if(p)p->Release();}
    Com(const Com&)=delete;Com& operator=(const Com&)=delete;
    T** put(){if(p){p->Release();p=nullptr;}return &p;}
    T* operator->()const{return p;}
    explicit operator bool()const{return p!=nullptr;}
};
std::string error(const char* operation,HRESULT hr){char text[32]{};std::snprintf(text,sizeof(text),"0x%08lX",static_cast<unsigned long>(hr));return std::string(operation)+": "+text;}
void check(HRESULT hr,const char* op){if(FAILED(hr))throw std::runtime_error(error(op,hr));}
struct MfRuntime{
    HMODULE dll{};bool started=false;
    decltype(&MFStartup) startup{};decltype(&MFShutdown) shutdown{};
    decltype(&MFCreateMediaType) create_type{};decltype(&MFCreateSample) create_sample{};
    decltype(&MFCreateMemoryBuffer) create_buffer{};decltype(&MFCreateAlignedMemoryBuffer) create_aligned{};
    template<class T>T proc(const char* name){auto p=GetProcAddress(dll,name);if(!p)throw DecoderUnavailable(std::string("Media Foundation: отсутствует ")+name);return reinterpret_cast<T>(p);}
    MfRuntime(){
        dll=LoadLibraryExW(L"mfplat.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!dll)throw DecoderUnavailable("Media Foundation не установлена в Windows");
        try{startup=proc<decltype(startup)>("MFStartup");shutdown=proc<decltype(shutdown)>("MFShutdown");create_type=proc<decltype(create_type)>("MFCreateMediaType");create_sample=proc<decltype(create_sample)>("MFCreateSample");create_buffer=proc<decltype(create_buffer)>("MFCreateMemoryBuffer");create_aligned=proc<decltype(create_aligned)>("MFCreateAlignedMemoryBuffer");
            check(startup(MF_VERSION,MFSTARTUP_FULL),"MFStartup H264");started=true;}
        catch(...){FreeLibrary(dll);dll=nullptr;throw;}
    }
    ~MfRuntime(){if(started)shutdown();if(dll)FreeLibrary(dll);}
};
struct WipeMemory{std::vector<std::uint8_t>& data;bool sensitive;~WipeMemory(){if(sensitive&&!data.empty())SecureZeroMemory(data.data(),data.size());}};
void wipe_pixels(std::optional<CameraFrame>& frame,bool sensitive)noexcept{if(sensitive&&frame&&!frame->bgra.empty())SecureZeroMemory(frame->bgra.data(),frame->bgra.size());}
struct WipeOutput{std::optional<CameraFrame>& frame;bool sensitive;~WipeOutput(){wipe_pixels(frame,sensitive);}};
struct Locked {IMFMediaBuffer* b=nullptr;~Locked(){if(b)b->Unlock();}};
constexpr std::size_t max_frame_bytes=16*1024*1024,max_input=4*1024*1024;
}
struct H264Decoder::Impl{
    MfRuntime mf;Com<IMFTransform> decoder;DWORD input=0,output=0;
    std::optional<std::uint32_t> first,previous;unsigned count=0;bool accepted_sps=false,ended=false;const bool sensitive;
    explicit Impl(bool privacy):sensitive(privacy){
        auto hr=CoCreateInstance(__uuidof(CMSH264DecoderMFT),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(decoder.put()));
        if(hr==REGDB_E_CLASSNOTREG||hr==HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND))throw DecoderUnavailable("Нативный H.264 decoder Windows не установлен");
        check(hr,"Создание H264 decoder");
        // Native decoder latency hint; the transform may decline this optional attribute.
        Com<IMFAttributes> attrs;if(SUCCEEDED(decoder->GetAttributes(attrs.put()))&&attrs)attrs->SetUINT32(MF_LOW_LATENCY,TRUE);
        DWORD ni=0,no=0;check(decoder->GetStreamCount(&ni,&no),"H264 streams");if(ni!=1||no!=1)throw std::runtime_error("H264: неподдерживаемые потоки декодера");
        hr=decoder->GetStreamIDs(1,&input,1,&output);if(hr!=E_NOTIMPL)check(hr,"H264 IDs");
        Com<IMFMediaType> type;check(mf.create_type(type.put()),"H264 input type");
        check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"H264 major type");check(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264),"H264 subtype");
        check(type->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_MixedInterlaceOrProgressive),"H264 interlace");
        check(decoder->SetInputType(input,type.p,0),"H264 SetInputType");
        negotiate();
        check(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0),"H264 begin");
        check(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0),"H264 start");
    }
    ~Impl(){if(decoder){decoder->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH,0);decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING,0);}}
    void negotiate(){
        for(DWORD i=0;i<64;++i){Com<IMFMediaType> t;auto hr=decoder->GetOutputAvailableType(output,i,t.put());if(hr==MF_E_NO_MORE_TYPES)break;check(hr,"H264 output type");
            GUID subtype{};if(FAILED(t->GetGUID(MF_MT_SUBTYPE,&subtype))||subtype!=MFVideoFormat_NV12)continue;
            UINT64 dims=0;if(SUCCEEDED(t->GetUINT64(MF_MT_FRAME_SIZE,&dims))){auto w=UINT32(dims>>32),h=UINT32(dims);if(w>1920||h>1088)throw std::runtime_error("H264: размер кадра превышает 1920x1088");}
            check(decoder->SetOutputType(output,t.p,0),"H264 SetOutputType NV12");return;
        }throw std::runtime_error("H264: декодер не предложил формат NV12");
    }
    void make_sample(Com<IMFSample>& sample,DWORD size,DWORD align){
        check(mf.create_sample(sample.put()),"H264 sample");Com<IMFMediaBuffer> b;
        if(align){if((align&(align-1))||align>4096)throw std::runtime_error("H264: неверное выравнивание");check(mf.create_aligned(size,align-1,b.put()),"H264 aligned buffer");}
        else check(mf.create_buffer(size,b.put()),"H264 buffer");
        check(sample->AddBuffer(b.p),"H264 AddBuffer");
    }
    CameraFrame pixels(IMFSample* sample){
        Com<IMFMediaType> t;check(decoder->GetOutputCurrentType(output,t.put()),"H264 output format");GUID subtype{};check(t->GetGUID(MF_MT_SUBTYPE,&subtype),"H264 output subtype");
        if(subtype!=MFVideoFormat_NV12)throw std::runtime_error("H264: формат выхода изменился");
        UINT64 dims=0;check(t->GetUINT64(MF_MT_FRAME_SIZE,&dims),"H264 frame size");auto w=UINT32(dims>>32),h=UINT32(dims);
        if(w<2||h<2||w>1920||h>1088||(w&1)||(h&1))throw std::runtime_error("H264: недопустимый размер декодированного кадра");
        UINT32 attr=0;auto stride=w;if(SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE,&attr))){auto signed_stride=static_cast<LONG>(attr);if(signed_stride){if(signed_stride<static_cast<LONG>(w)||signed_stride>4096)throw std::runtime_error("H264: недопустимый NV12 stride");stride=static_cast<unsigned>(signed_stride);}}
        VideoCrop crop{0,0,w,h};MFVideoArea area{};UINT32 got=0;
        auto hr=t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE,reinterpret_cast<UINT8*>(&area),sizeof(area),&got);
        if(FAILED(hr)){got=0;hr=t->GetBlob(MF_MT_GEOMETRIC_APERTURE,reinterpret_cast<UINT8*>(&area),sizeof(area),&got);}
        if(SUCCEEDED(hr)&&got==sizeof(area)&&area.OffsetX.fract==0&&area.OffsetY.fract==0&&area.OffsetX.value>=0&&area.OffsetY.value>=0&&area.Area.cx>0&&area.Area.cy>0){
            VideoCrop c{unsigned(area.OffsetX.value),unsigned(area.OffsetY.value),unsigned(area.Area.cx),unsigned(area.Area.cy)};
            if(c.x<=w&&c.y<=h&&c.width<=w-c.x&&c.height<=h-c.y&&!(c.x&1)&&!(c.y&1)&&!(c.width&1)&&!(c.height&1))crop=c;
        }
        auto matrix=w>=1280?YuvMatrix::bt709:YuvMatrix::bt601;if(SUCCEEDED(t->GetUINT32(MF_MT_YUV_MATRIX,&attr))){if(attr==MFVideoTransferMatrix_BT709)matrix=YuvMatrix::bt709;else if(attr==MFVideoTransferMatrix_BT601)matrix=YuvMatrix::bt601;}
        bool full=SUCCEEDED(t->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,&attr))&&attr==MFNominalRange_0_255;
        Com<IMFMediaBuffer> buffer;check(sample->ConvertToContiguousBuffer(buffer.put()),"H264 contiguous buffer");
        Com<IMF2DBuffer> two;auto q=buffer->QueryInterface(IID_PPV_ARGS(two.put()));
        if(SUCCEEDED(q)){
            DWORD length=0;check(two->GetContiguousLength(&length),"NV12 length");if(!length||length>max_frame_bytes)throw std::runtime_error("NV12: превышен предел буфера");
            std::vector<std::uint8_t> memory(length);WipeMemory wipe{memory,sensitive};check(two->ContiguousCopyTo(memory.data(),length),"NV12 copy");
            if(length==std::size_t(w)*h*3/2)stride=w;
            return nv12_bgra(memory,w,h,stride,crop,matrix,full);
        }
        BYTE* ptr=nullptr;DWORD len=0,max=0;check(buffer->Lock(&ptr,&max,&len),"NV12 Lock");Locked unlock{buffer.p};
        if(!ptr||len>max||len>max_frame_bytes)throw std::runtime_error("NV12: неверный размер буфера");
        if(len==std::size_t(w)*h*3/2)stride=w;
        return nv12_bgra(std::span<const std::uint8_t>(ptr,len),w,h,stride,crop,matrix,full);
    }
    std::optional<CameraFrame> output_frames(){
        std::optional<CameraFrame> latest;WipeOutput wipe_latest{latest,sensitive};unsigned changes=0;
        for(unsigned i=0;i<32;++i){
            MFT_OUTPUT_STREAM_INFO info{};check(decoder->GetOutputStreamInfo(output,&info),"H264 output stream");
            Com<IMFSample> provided;MFT_OUTPUT_DATA_BUFFER b{};b.dwStreamID=output;
            if(!(info.dwFlags&(MFT_OUTPUT_STREAM_PROVIDES_SAMPLES|MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))){
                auto size=info.cbSize;if(!size)size=static_cast<DWORD>(1920*1088*3/2);if(size>max_frame_bytes)throw std::runtime_error("H264: предел буфера декодера");make_sample(provided,size,info.cbAlignment);b.pSample=provided.p;
            }
            DWORD status=0;auto hr=decoder->ProcessOutput(0,1,&b,&status);Com<IMFCollection> events;events.p=b.pEvents;Com<IMFSample> owned;
            if(b.pSample&&b.pSample!=provided.p)owned.p=b.pSample;
            if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT){wipe_latest.sensitive=false;return latest;}
            if(hr==MF_E_TRANSFORM_STREAM_CHANGE){if(++changes>4)throw std::runtime_error("H264: слишком много изменений формата");negotiate();continue;}
            check(hr,"H264 ProcessOutput");
            if(((b.dwStatus&MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE)==MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE)||!b.pSample)continue;
            wipe_pixels(latest,sensitive);latest=pixels(b.pSample);++count;
        }throw std::runtime_error("H264: превышен предел выходных кадров");
    }
    std::optional<CameraFrame> push(const rtp::AccessUnit& au){
        if(ended)throw std::runtime_error("H264: поток завершён");
        const auto inspect=check_h264_annexb(au.annexb);if(!inspect.valid)throw std::runtime_error("H264: некорректный SPS/Annex B или разрешение выше лимита");
        if(inspect.has_sps)accepted_sps=true;if(!accepted_sps)return {};
        if(au.annexb.empty()||au.annexb.size()>max_input)throw std::runtime_error("H264: предел access unit");
        auto size=static_cast<DWORD>(au.annexb.size());Com<IMFSample> sample;make_sample(sample,size,0);Com<IMFMediaBuffer> buffer;check(sample->GetBufferByIndex(0,buffer.put()),"H264 input buffer");
        {BYTE* ptr=nullptr;DWORD max=0;check(buffer->Lock(&ptr,&max,nullptr),"H264 input lock");Locked lock{buffer.p};if(!ptr||size>max)throw std::runtime_error("H264: неверный входной буфер");memcpy(ptr,au.annexb.data(),size);}
        check(buffer->SetCurrentLength(size),"H264 input length");
        if(!first)first=au.timestamp;auto delta=static_cast<std::int32_t>(au.timestamp-*first);
        auto time=std::max<std::int64_t>(0,static_cast<std::int64_t>(delta)*10000000/90000);
        auto duration=std::int64_t(333333);if(previous){auto diff=static_cast<std::int32_t>(au.timestamp-*previous);if(diff>0&&diff<180000)duration=std::int64_t(diff)*10000000/90000;}previous=au.timestamp;
        check(sample->SetSampleTime(time),"H264 timestamp");check(sample->SetSampleDuration(duration),"H264 duration");
        if(au.idr)check(sample->SetUINT32(MFSampleExtension_CleanPoint,1),"H264 clean point");
        std::optional<CameraFrame> latest;WipeOutput wipe_latest{latest,sensitive};auto hr=decoder->ProcessInput(input,sample.p,0);
        if(hr==MF_E_NOTACCEPTING){latest=output_frames();hr=decoder->ProcessInput(input,sample.p,0);}
        check(hr,"H264 ProcessInput");auto next=output_frames();if(next){wipe_pixels(latest,sensitive);latest=std::move(next);}wipe_latest.sensitive=false;return latest;
    }
    std::optional<CameraFrame> drain(){
        if(ended)return {};ended=true;check(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM,input),"H264 end");check(decoder->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN,0),"H264 drain");return output_frames();
    }
};
H264Decoder::H264Decoder(bool sensitive):impl_(std::make_unique<Impl>(sensitive)){}
H264Decoder::~H264Decoder()=default;
std::optional<CameraFrame> H264Decoder::push(const rtp::AccessUnit& au){return impl_->push(au);}
std::optional<CameraFrame> H264Decoder::drain(){return impl_->drain();}
unsigned H264Decoder::decoded()const{return impl_->count;}
}
