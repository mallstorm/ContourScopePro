#include "contour/camera_player_win.hpp"
#include "contour/rtsp_client_win.hpp"
#include "contour/h264_decoder_win.hpp"
#include <windows.h>
#include <objbase.h>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace{
using Clock=std::chrono::steady_clock;
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());s.clear();}
struct Secret{std::string& s;~Secret(){wipe(s);}};
}
NativeCameraPlayer::~NativeCameraPlayer(){stop();}
CameraPlayState NativeCameraPlayer::state()const{std::lock_guard lock(mutex_);return state_;}
void NativeCameraPlayer::phase(CameraPlayPhase p,std::string note,bool unavailable){
    std::function<void()> cb;{std::lock_guard lock(mutex_);state_.phase=p;state_.note=std::move(note);state_.unavailable=unavailable;if(p==CameraPlayPhase::failed||p==CameraPlayPhase::off||p==CameraPlayPhase::receiving)state_.frame.reset();cb=notify_;}if(cb)cb();
}
void NativeCameraPlayer::publish(CameraFrame frame,unsigned decoded,unsigned lost){
    auto shared=std::make_shared<const CameraFrame>(std::move(frame));std::function<void()> cb;
    {std::lock_guard lock(mutex_);state_.phase=CameraPlayPhase::playing;state_.frame=std::move(shared);state_.decoded=decoded;state_.lost=lost;state_.note="Видео H.264 · "+std::to_string(state_.frame->width)+"×"+std::to_string(state_.frame->height)+" · кадры "+std::to_string(decoded)+" · потери RTP "+std::to_string(lost);cb=notify_;}if(cb)cb();
}
void NativeCameraPlayer::start(rtsp::Uri uri,std::string user,std::string password,std::function<void()> notify){
    stop();{std::lock_guard lock(mutex_);state_={CameraPlayPhase::connecting,"Подключение к камере…",{}};notify_=std::move(notify);}
    worker_=std::jthread([this,uri=std::move(uri),user=std::move(user),password=std::move(password)](std::stop_token stop)mutable{
        Secret u{user},p{password};
        try{
            auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw std::runtime_error("COM для H.264 недоступен");struct Com{~Com(){CoUninitialize();}} com;
            auto decoder=std::make_unique<H264Decoder>(); // verify OS capability before contacting camera
            RtspSession session(uri,std::move(user),std::move(password),stop);
            phase(CameraPlayPhase::receiving,"RTSP PLAY подтверждён · ожидается фактически декодированный кадр");
            auto last=Clock::now(),reset_window=last;unsigned lost=0,decoded_base=0,resets=0;
            while(!stop.stop_requested()){
                auto unit=session.receive(stop,std::chrono::milliseconds(180));
                if(session.lost()!=lost){
                    if(Clock::now()-reset_window>std::chrono::seconds(10)){reset_window=Clock::now();resets=0;}
                    if(++resets>8)throw std::runtime_error("RTSP: слишком много разрывов видеоданных");
                    decoded_base+=decoder->decoded();decoder=std::make_unique<H264Decoder>();lost=session.lost();
                    phase(CameraPlayPhase::receiving,"RTSP: восстановление после потерь · ожидается ключевой кадр");
                }
                if(unit){
                    if(auto frame=decoder->push(*unit)){last=Clock::now();publish(std::move(*frame),decoded_base+decoder->decoded(),lost);}
                }
                if(Clock::now()-last>std::chrono::seconds(20))throw std::runtime_error("RTSP: не получен подтверждённый кадр H.264 за 20 секунд");
            }
            session.close();phase(CameraPlayPhase::off,"Отключено");
        }catch(const DecoderUnavailable& e){phase(CameraPlayPhase::failed,e.what(),true);}
        catch(const std::exception& e){phase(stop.stop_requested()?CameraPlayPhase::off:CameraPlayPhase::failed,stop.stop_requested()?"Отключено":e.what());}
    });
}
void NativeCameraPlayer::stop(){
    {std::lock_guard lock(mutex_);notify_={};}
    if(worker_.joinable()){worker_.request_stop();worker_.join();}
    {std::lock_guard lock(mutex_);state_={};}
}
}
