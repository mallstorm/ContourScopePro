#include <windows.h>
#include "contour/qr_scan_win.hpp"
#include "contour/qr_camera_win.hpp"
#include "contour/qr_camera_ui_state.hpp"
#include "../src/qr_camera_callback.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <chrono>
#include <utility>
#include <thread>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
using namespace contour;
namespace {
void require(bool ok,const char* note){if(!ok)throw std::runtime_error(note);}
struct Temporary {
    std::filesystem::path path;
    Temporary(){wchar_t root[MAX_PATH]{},name[MAX_PATH]{};auto n=GetTempPathW(MAX_PATH,root);if(!n||n>=MAX_PATH||!GetTempFileNameW(root,L"cqr",0,name))throw std::runtime_error("temp file");path=name;}
    ~Temporary(){std::error_code e;std::filesystem::remove(path,e);}
    void write(const std::vector<std::uint8_t>& bytes){std::ofstream f(path,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));require(bool(f),"fixture write");}
};
// Independent ReportLab QR (byte content: socks5://127.0.0.1:23456).
constexpr std::array<std::string_view,25> qr={
    "1111111001000010001111111",
    "1000001011011001001000001",
    "1011101001110010101011101",
    "1011101011010100001011101",
    "1011101000101110001011101",
    "1000001010100101001000001",
    "1111111010101010101111111",
    "0000000000001001000000000",
    "1111101111101101110101010",
    "1111010111000010010001000",
    "1000001101011101001110111",
    "1001100111110000111110010",
    "0001111001010100001011110",
    "1111100100101010010001100",
    "1010101011000101001110111",
    "1001010111101011000110010",
    "1001111101001101111110101",
    "0000000010100010100011010",
    "1111111010111010101010111",
    "1000001001110001100011001",
    "1011101011111101111110100",
    "1011101011101011101010011",
    "1011101010101010110000001",
    "1000001010110011111011001",
    "1111111010100101010010111"
};
// Independent ReportLab ECC200 Data Matrix (byte content: contour.invalid/).
constexpr std::array<std::string_view,44> dm={
    "10101010101010101010101010101010101010101010",
    "10001101110110110010011000101111101111000011",
    "10010011001110011011001000000000110011101000",
    "11000110101000111010011111000100001101100111",
    "10001110101100100010101111011011000000010100",
    "10001010010100001111011000100111011111100111",
    "10111010000101010110101010001001101100111110",
    "10000010001101010010111100110000000011011111",
    "11100101110010111001101111011011011111011100",
    "10011110000110100111011000110010100000000101",
    "11000001100001010100001100100011110010011010",
    "11101110100011101101111001101111101010101011",
    "11100001010000100111001001011010011100100010",
    "10010110000101011111011010110101101000011111",
    "10101010100011111011001010001001001010011100",
    "10110001100000000011011101101010110111110001",
    "10000000111100001101101111011001000101110100",
    "11100111110010100001111000010101110111100111",
    "11111111000110101101001100111011001001001000",
    "11100101101111110000011110011000001110001011",
    "10011001100101101011001001000111110001000110",
    "11111111111111111111111111111111111111111111",
    "10101010101010101010101010101010101010101010",
    "11101010110101100110111100000111001011001001",
    "10011011110101111011001001111100101010010000",
    "10011101101010010001111001110111100000000101",
    "11100001000100001101101010100101010111101000",
    "10011011111011011010011100100101111111101001",
    "11100011100110101011001010001001111110101010",
    "10000100010011011011111000010001011110011101",
    "11101111100101100010001110000010010011001010",
    "11101101100010010011111001011010100110111001",
    "11101011110101010100101001011100110111110100",
    "10000111100101100100011111110011000001001101",
    "10000101000010100000001010101101111001101010",
    "10100111000111010100111011010011100000011001",
    "11100011100010000011101011111000010000000010",
    "10010010100110100000011111111101101110001111",
    "11101111010110111101101001100011001100100010",
    "10100110011111010100111000001111011011000011",
    "10101010101101000111001111110110101010011000",
    "11111010100001111101111001000110001010110011",
    "10011101101001101001101010011010010011100010",
    "11111111111111111111111111111111111111111111"
};
// Upstream Apache-2.0 ZXing-C++ 3.2.2 sample abc-19x19C.png.
// Original blob d75bffbd195d6e58ed30b272e28bd36233277591, expected abcdefghijklmnopqrstuvwxyz.
const std::vector<std::uint8_t> aztec_png={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,126,0,0,0,126,1,0,0,0,0,202,88,152,37,0,0,0,169,73,68,65,84,120,1,181,212,135,13,132,64,12,68,209,145,92,128,75,114,235,46,105,11,176,244,15,95,228,10,152,33,63,210,38,16,255,25,15,140,118,142,83,218,181,92,144,173,228,130,209,206,38,128,142,35,45,119,208,54,32,104,73,163,2,76,48,201,168,182,9,179,57,101,2,232,209,47,46,56,37,21,192,190,179,76,48,217,163,215,136,43,104,19,112,36,85,192,5,225,3,154,83,177,179,0,27,240,121,173,70,50,193,36,250,52,97,128,15,56,159,225,144,109,130,61,58,122,5,48,193,100,7,173,236,73,124,0,61,170,215,47,129,35,19,140,118,150,10,218,7,64,240,254,183,141,202,4,175,58,5,159,134,244,0,255,241,192,3,135,91,139,143,137,207,111,164,0,0,0,0,73,69,78,68,174,66,96,130};
template<size_t N>std::vector<std::uint8_t> bmp(const std::array<std::string_view,N>& matrix,bool rotate=false){
    constexpr unsigned scale=6,pad=4;const unsigned size=(static_cast<unsigned>(N)+pad*2)*scale,row=(size*3+3)&~3u;
    std::vector<std::uint8_t> out(54+row*size,255);
    auto put=[&](unsigned pos,unsigned n,unsigned len){for(unsigned i=0;i<len;++i)out[pos+i]=static_cast<std::uint8_t>(n>>(i*8));};
    std::fill(out.begin(),out.begin()+54,0);out[0]='B';out[1]='M';put(2,static_cast<unsigned>(out.size()),4);put(10,54,4);put(14,40,4);put(18,size,4);put(22,size,4);put(26,1,2);put(28,24,2);put(34,row*size,4);
    for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){int mx=static_cast<int>(x/scale)-pad,my=static_cast<int>(y/scale)-pad;bool dark=false;
        if(mx>=0&&my>=0&&mx<static_cast<int>(N)&&my<static_cast<int>(N)){if(rotate)dark=matrix[N-1-static_cast<size_t>(mx)][static_cast<size_t>(my)]=='1';else dark=matrix[static_cast<size_t>(my)][static_cast<size_t>(mx)]=='1';}
        if(dark){auto off=54+(size-1-y)*row+x*3;out[off]=out[off+1]=out[off+2]=0;}
    }
    return out;
}
void scan(Temporary& file,const std::vector<std::uint8_t>& bytes,const std::string& expected){
    file.write(bytes);auto result=scan_qr_image(file.path);require(result.hits.size()==1&&result.hits.front().text==expected&&result.skipped==0,"exact decoded value");clear_qr_result(result);require(result.hits.empty(),"clear");
}
struct MfFixture{
    HMODULE dll=nullptr;HRESULT apartment=E_FAIL;bool started=false;
    decltype(&MFShutdown) shutdown=nullptr;decltype(&MFCreateSample) sample=nullptr;decltype(&MFCreateMemoryBuffer) buffer=nullptr;decltype(&MFCreate2DMediaBuffer) buffer2d=nullptr;
    template<class T>T resolve(const char* name){auto p=GetProcAddress(dll,name);require(p!=nullptr,"owned MF API unavailable");return reinterpret_cast<T>(p);}
    MfFixture(){apartment=CoInitializeEx(nullptr,COINIT_MULTITHREADED);require(SUCCEEDED(apartment),"owned MF apartment");try{dll=LoadLibraryExW(L"mfplat.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);require(dll!=nullptr,"owned MF system runtime");
        auto startup=resolve<decltype(&MFStartup)>("MFStartup");shutdown=resolve<decltype(shutdown)>("MFShutdown");sample=resolve<decltype(sample)>("MFCreateSample");buffer=resolve<decltype(buffer)>("MFCreateMemoryBuffer");buffer2d=resolve<decltype(buffer2d)>("MFCreate2DMediaBuffer");require(SUCCEEDED(startup(MF_VERSION,MFSTARTUP_FULL)),"owned MF startup");started=true;
    }catch(...){if(dll)FreeLibrary(dll);CoUninitialize();throw;}}
    ~MfFixture(){if(started)shutdown();if(dll)FreeLibrary(dll);if(SUCCEEDED(apartment))CoUninitialize();}
    struct Sample{IMFSample* p=nullptr;Sample()=default;Sample(const Sample&)=delete;Sample(Sample&& o)noexcept:p(std::exchange(o.p,nullptr)){}~Sample(){if(p)p->Release();}};
    Sample make(const std::vector<std::uint8_t>& bytes){
        Sample out;require(SUCCEEDED(sample(&out.p))&&out.p,"owned actual MF sample");IMFMediaBuffer* raw=nullptr;require(SUCCEEDED(buffer(static_cast<DWORD>(bytes.size()),&raw))&&raw,"owned actual MF buffer");
        struct Guard{IMFMediaBuffer* p;~Guard(){p->Release();}} guard{raw};BYTE* p=nullptr;DWORD max=0,current=0;require(SUCCEEDED(raw->Lock(&p,&max,&current))&&p&&max>=bytes.size(),"owned actual MF lock");
        std::copy(bytes.begin(),bytes.end(),p);require(SUCCEEDED(raw->Unlock()),"owned actual MF unlock");require(SUCCEEDED(raw->SetCurrentLength(static_cast<DWORD>(bytes.size())))&&SUCCEEDED(out.p->AddBuffer(raw)),"owned sample buffer attachment");return out;
    }
    Sample make_2d(unsigned w,unsigned h,const std::vector<std::uint8_t>& top_down,bool bottom_up){
        Sample out;require(SUCCEEDED(sample(&out.p))&&out.p,"owned actual MF 2D sample");IMFMediaBuffer* raw=nullptr;
        require(SUCCEEDED(buffer2d(w,h,MFVideoFormat_RGB32.Data1,bottom_up?TRUE:FALSE,&raw))&&raw,"owned actual MF 2D buffer");
        struct Guard{IMFMediaBuffer* p;~Guard(){p->Release();}} guard{raw};
        IMF2DBuffer2* two=nullptr;require(SUCCEEDED(raw->QueryInterface(IID_PPV_ARGS(&two)))&&two,"owned actual IMF2DBuffer2");
        struct TwoGuard{IMF2DBuffer2* p;~TwoGuard(){p->Release();}} two_guard{two};
        BYTE* first=nullptr,*base=nullptr;LONG stride=0;DWORD length=0;require(SUCCEEDED(two->Lock2DSize(MF2DBuffer_LockFlags_Write,&first,&stride,&base,&length)),"owned MF 2D write lock");
        {
            struct Unlock{IMF2DBuffer2* p;~Unlock(){p->Unlock2D();}} unlock{two};
            const auto off=static_cast<size_t>(reinterpret_cast<std::uintptr_t>(first)-reinterpret_cast<std::uintptr_t>(base));
            const auto pitch=static_cast<size_t>(stride<0?-stride:stride);const auto row=static_cast<size_t>(w)*4;
            require(first&&base&&pitch>=row&&off<=length&&top_down.size()==(row+8)*h&&((stride<0&&off>=pitch*(h-1)&&row<=length-off)||(stride>0&&pitch*(h-1)<=length-off&&row<=length-off-pitch*(h-1))),"owned MF 2D layout");
            for(unsigned y=0;y<h;++y)std::copy_n(top_down.data()+y*(row+8),row,base+(stride<0?off-y*pitch:off+y*pitch));
        }
        require(SUCCEEDED(out.p->AddBuffer(raw)),"owned 2D sample attachment");return out;
    }
};
template<size_t N>std::vector<std::uint8_t> rgb(const std::array<std::string_view,N>& matrix,bool rotate,bool upside,bool blank=false){
    constexpr unsigned side=(N+8)*6,pitch=side*4+8;std::vector<std::uint8_t> data(pitch*side,255);
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){int mx=static_cast<int>(x/6)-4,my=static_cast<int>(y/6)-4;bool dark=false;
        if(!blank&&mx>=0&&my>=0&&mx<static_cast<int>(N)&&my<static_cast<int>(N))dark=rotate?matrix[N-1-static_cast<size_t>(mx)][static_cast<size_t>(my)]=='1':matrix[static_cast<size_t>(my)][static_cast<size_t>(mx)]=='1';
        const auto offset=(upside?side-1-y:y)*pitch+x*4;data[offset]=data[offset+1]=data[offset+2]=dark?0:255;data[offset+3]=0;
    }return data;
}
void camera_frames(){
    using namespace qr_camera_detail;using namespace std::chrono_literals;
    MfFixture mf;constexpr unsigned side=(qr.size()+8)*6,pitch=side*4+8;
    auto qr_sample=mf.make(rgb(qr,false,false)),rotated=mf.make(rgb(qr,true,true)),blank=mf.make(rgb(qr,false,false,true));
    std::stop_source stop;
    auto analyze=[&](IMFSample* sample,unsigned w,unsigned h,long s){auto frame=rgb32_frame(sample,w,h,s,stop.get_token());return decode_qr_luminance(frame.luminance,w,h,stop.get_token());};
    auto first=analyze(qr_sample.p,side,side,pitch);require(first.hits.size()==1&&first.hits.front().text=="socks5://127.0.0.1:23456","real MF RGB32 QR");clear_qr_result(first);
    auto second=analyze(rotated.p,side,side,-static_cast<long>(pitch));require(second.hits.size()==1&&second.hits.front().text=="socks5://127.0.0.1:23456","real MF negative-stride rotated QR");clear_qr_result(second);
    constexpr unsigned dm_side=(dm.size()+8)*6,dm_pitch=dm_side*4+8;auto dm_sample=mf.make(rgb(dm,false,false));auto matrix=analyze(dm_sample.p,dm_side,dm_side,dm_pitch);require(matrix.hits.size()==1&&matrix.hits.front().text=="contour.invalid/","real MF Data Matrix");clear_qr_result(matrix);
    require(analyze(blank.p,side,side,pitch).hits.empty(),"real MF blank decoded");
    for(bool upside:{false,true}){auto surface=mf.make_2d(side,side,rgb(qr,upside,false),upside);auto result=analyze(surface.p,side,side,0);require(result.hits.size()==1&&result.hits.front().text=="socks5://127.0.0.1:23456","real IMF2DBuffer2 actual stride");clear_qr_result(result);}
    auto short_sample=mf.make(std::vector<std::uint8_t>(8,0));auto refused=[&](IMFSample* sample,unsigned w,unsigned h,long stride){bool failed=false;try{(void)rgb32_frame(sample,w,h,stride,stop.get_token());}catch(const std::exception&){failed=true;}require(failed,"malformed or oversized MF sample accepted");};
    refused(short_sample.p,side,side,pitch);refused(qr_sample.p,side,side,pitch-12);refused(qr_sample.p,1281,720,pitch);refused(qr_sample.p,side,side,0);refused(nullptr,side,side,pitch);
    // Exercise the actual production COM callback with owned sample deliveries.
    auto* callback=new Callback(stop.get_token());struct CallbackGuard{Callback* p;~CallbackGuard(){p->Release();}} guard{callback};
    callback->arm();bool duplicate_arm=false;try{callback->arm();}catch(const std::exception&){duplicate_arm=true;}require(duplicate_arm,"two concurrent camera reads accepted");
    std::atomic<bool> received{false};std::jthread producer([&]{received=SUCCEEDED(callback->OnReadSample(S_OK,0,0,0,blank.p))&&SUCCEEDED(callback->OnReadSample(S_OK,0,0,0,qr_sample.p));});producer.join();require(received.load(),"owned independent callback delivery");
    std::stop_source stale;bool stale_refused=false;try{(void)callback->wait(stale.get_token());}catch(const std::exception&){stale_refused=true;}require(stale_refused,"wrong exact callback token accepted");
    auto packet=callback->wait(stop.get_token());require(packet.sample.p==blank.p,"duplicate callback replaced first frame");
    callback->arm();require(SUCCEEDED(callback->OnReadSample(S_OK,0,0,0,qr_sample.p)),"queued callback delivery");stop.request_stop();
    bool late=false;try{(void)callback->wait(stop.get_token());}catch(const std::exception&){late=true;}require(late,"queued completion accepted after stop");
    callback->disarm();require(SUCCEEDED(callback->OnReadSample(S_OK,0,0,0,qr_sample.p))&&SUCCEEDED(callback->OnFlush(0)),"late disarmed callback must safely return");callback->wait_flush();
    bool after_disarm=false;try{callback->arm();}catch(const std::exception&){after_disarm=true;}require(after_disarm,"disarmed camera rearmed");
    std::stop_source run;int reads=0,previews=0;
    auto result=scan_frames([&](std::stop_token t)->std::optional<QrCameraFrame>{++reads;return rgb32_frame(reads==1?blank.p:qr_sample.p,side,side,pitch,t);},run.get_token(),[&](const QrCameraFrame& f){++previews;require(f.width==side&&f.height==side&&f.luminance.size()==side*side,"borrowed preview");},3s);
    require(result.hits.size()==1&&result.hits.front().text=="socks5://127.0.0.1:23456"&&reads==2&&previews==2,"camera first result / no further acquisition");clear_qr_result(result);
    std::stop_source cancelled;int delivered=0;bool rejected=false;try{(void)scan_frames([&](std::stop_token t)->std::optional<QrCameraFrame>{auto frame=rgb32_frame(qr_sample.p,side,side,pitch,t);cancelled.request_stop();return frame;},cancelled.get_token(),[&](const QrCameraFrame&){++delivered;},3s);}catch(const std::exception&){rejected=true;}
    require(rejected&&delivered==0,"late frame delivered after stop");
    std::stop_source during_preview;bool no_result=false;try{(void)scan_frames([&](std::stop_token t)->std::optional<QrCameraFrame>{return rgb32_frame(qr_sample.p,side,side,pitch,t);},during_preview.get_token(),[&](const QrCameraFrame&){during_preview.request_stop();},3s);}catch(const std::exception&){no_result=true;}require(no_result,"result emitted after preview canceled");
    // These public entry points reject before MF enumeration/activation. Never open a runner camera.
    std::stop_source never;bool no_selection=false,no_ticket=false,pre_cancel=false;
    try{(void)scan_qr_camera(L"",never.get_token());}catch(const std::exception&){no_selection=true;}
    try{(void)scan_qr_camera(L"not-an-authorized-device",{});}catch(const std::exception&){no_ticket=true;}
    never.request_stop();try{(void)scan_qr_camera(L"not-an-authorized-device",never.get_token());}catch(const std::exception&){pre_cancel=true;}
    require(no_selection&&no_ticket&&pre_cancel,"camera activation without explicit selection/stop ticket");
    std::cout<<"PASS owned Media Foundation RGB32 samples: positive/negative stride and real IMF2DBuffer2, QR rotated/Data Matrix/blank/malformed, one outstanding real callback, late stop/flush and exact first valid result; no device activated or network access"<<std::endl;
}

}
int main(){try{
    Temporary file;scan(file,bmp(qr),"socks5://127.0.0.1:23456");scan(file,bmp(qr,true),"socks5://127.0.0.1:23456");
    scan(file,bmp(dm),"contour.invalid/");scan(file,aztec_png,"abcdefghijklmnopqrstuvwxyz");
    auto blank=bmp(qr);std::fill(blank.begin()+54,blank.end(),255);file.write(blank);require(scan_qr_image(file.path).hits.empty(),"blank image decoded");
    auto expect_refused=[&](std::vector<std::uint8_t> bytes){file.write(bytes);bool refused=false;try{(void)scan_qr_image(file.path);}catch(const std::exception&){refused=true;}require(refused,"malformed file accepted");};
    expect_refused({1,2,3,4,5,6,7,8,9});expect_refused({137,80,78,71,13,10,26,10});
    auto oversized=bmp(qr);oversized[18]=0;oversized[19]=0;oversized[20]=1;oversized[21]=0;expect_refused(oversized);
    file.write(bmp(qr));std::stop_source stop;stop.request_stop();bool cancelled=false;try{(void)scan_qr_image(file.path,stop.get_token());}catch(const std::exception&){cancelled=true;}require(cancelled,"cancel ignored");
    camera_frames();
    QrUiCaptureGate gate;require(!gate.begin(false),"hidden camera operation started");auto one=gate.begin(true);require(one&&gate.accepts(*one,true)&&!gate.begin(true)&&!gate.accepts(*one,false),"exact visible single camera gate");gate.cancel();require(!gate.accepts(*one,true)&&!gate.begin(true)&&!gate.finish(*one,true,true),"cancelled camera generation emitted or restarted before cleanup");auto two=gate.begin(true);require(two&&*two!=*one&&!gate.finish(*one,true,true)&&gate.accepts(*two,true),"stale completion changed new operation");require(gate.finish(*two,true,true)&&!gate.pending(),"accepted camera completion refused");auto three=gate.begin(true);require(three&&!gate.finish(*three,true,false)&&gate.blocked()&&!gate.begin(true),"unconfirmed cleanup allowed another camera");QrUiCaptureGate hidden;auto four=hidden.begin(true);require(four&&!hidden.finish(*four,false,true)&&!hidden.pending()&&hidden.begin(true).has_value(),"invisible completion not discarded or clean gate not released");
    std::cout<<"PASS local QR UI generation gate: explicit visible start, one owner, stale/cancel/hide reject, exact cleanup required before restart"<<std::endl;
    std::cout<<"PASS real WIC BMP and PNG; independent QR/rotated QR/Data Matrix, Aztec pinned sample, blank/malformed/cancel"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"QR fixture: "<<e.what()<<std::endl;return 1;}}
