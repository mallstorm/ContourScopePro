#include "contour/camera_player_win.hpp"
#include "contour/rtsp_client_win.hpp"
#include "contour/raw_stream_win.hpp"
#include "contour/h264_decoder_win.hpp"
#include <windows.h>
#include <objbase.h>
#include <chrono>
#include <mutex>
#include <stdexcept>
namespace contour {
namespace{
using Clock=std::chrono::steady_clock;
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());s.clear();}
struct Secret{std::string& s;~Secret(){wipe(s);}};
void wipe_frame(CameraFrame& f)noexcept{if(!f.bgra.empty())SecureZeroMemory(f.bgra.data(),f.bgra.size());}
struct FrameSecret{CameraFrame& f;~FrameSecret(){wipe_frame(f);}};
struct UnitSecret{std::optional<rtp::AccessUnit>& unit;~UnitSecret(){if(unit&&!unit->annexb.empty())SecureZeroMemory(unit->annexb.data(),unit->annexb.size());}};
struct ScopedLaunch{rtsp::Uri uri;std::function<RtspCredentials()> provider;~ScopedLaunch(){wipe(uri.target);}};
struct LaunchSecrets{rtsp::Uri uri;std::string user,password;~LaunchSecrets(){wipe(user);wipe(password);wipe(uri.target);}};
}
struct NativeCameraPlayer::Shared{
    mutable std::mutex mutex;
    CameraPlayState state;
    bool revoked=false;
    const std::shared_ptr<RawStreamScopeLease> scope;
    explicit Shared(std::uint64_t generation,std::shared_ptr<RawStreamScopeLease> lease={}):scope(std::move(lease)){state.phase=CameraPlayPhase::connecting;state.note="Подключение к камере…";state.generation=generation;}
    void phase(std::stop_token stop,CameraPlayPhase p,std::string note,bool unavailable=false){
        std::lock_guard lock(mutex);if(revoked||stop.stop_requested())return;
        if(scope&&scope->revoked()&&p!=CameraPlayPhase::failed&&p!=CameraPlayPhase::off)return;
        state.phase=p;state.note=std::move(note);state.unavailable=unavailable;
        if(p==CameraPlayPhase::failed||p==CameraPlayPhase::off||p==CameraPlayPhase::receiving)state.frame.reset();
        if(p==CameraPlayPhase::failed||p==CameraPlayPhase::off)state.cleanup_pending=true;
    }
    void publish(std::stop_token stop,CameraFrame frame,unsigned decoded,unsigned lost){
        FrameSecret input{frame};
        // Existing snapshots are immutable. Revocation releases our reference;
        // pixels are wiped when the last already-issued snapshot is released.
        auto fresh=std::shared_ptr<CameraFrame>(new CameraFrame(std::move(frame)),[](CameraFrame* f){if(f){wipe_frame(*f);delete f;}});
        std::lock_guard lock(mutex);if(revoked||stop.stop_requested()||(scope&&scope->revoked()))return;
        state.phase=CameraPlayPhase::playing;state.frame=std::move(fresh);state.decoded=decoded;state.lost=lost;
        state.note="Видео H.264 · "+std::to_string(state.frame->width)+"×"+std::to_string(state.frame->height)+" · кадры "+std::to_string(decoded)+" · потери RTP "+std::to_string(lost);
    }
    void revoke(bool pending){
        std::lock_guard lock(mutex);revoked=true;
        state.frame.reset();state.phase=CameraPlayPhase::off;state.decoded=state.lost=0;state.unavailable=false;state.cleanup_pending=pending;
        try{state.note=pending?"Отключено · завершение сеанса":"Отключено";}catch(...){state.note.clear();}
    }
    void reaped(){
        std::lock_guard lock(mutex);state.cleanup_pending=false;if(scope&&scope->revoked()){state.frame.reset();if(state.phase!=CameraPlayPhase::failed){state.phase=CameraPlayPhase::off;state.decoded=state.lost=0;revoked=true;}}if(revoked)try{state.note="Отключено";}catch(...){state.note.clear();}
    }
};
NativeCameraPlayer::~NativeCameraPlayer(){stop();}
CameraPlayState NativeCameraPlayer::state()const{
    if(!shared_)return {};std::lock_guard lock(shared_->mutex);
    auto state=shared_->state;
    // Never call a passive network observation on the UI. The owner worker
    // and G1 monitor revalidate; an already issued snapshot is caller-owned.
    if(shared_->scope&&shared_->scope->revoked()){
        state.frame.reset();state.decoded=state.lost=0;
        if(state.phase!=CameraPlayPhase::off&&state.phase!=CameraPlayPhase::failed){state.phase=CameraPlayPhase::off;state.note="Локальный сеанс остановлен";state.cleanup_pending=true;}
    }
    return state;
}
bool NativeCameraPlayer::poll_cleanup(){
    if(worker_.joinable()){
        // A cooperative token or last callback is not proof the worker exited.
        if(WaitForSingleObject(worker_.native_handle(),0)!=WAIT_OBJECT_0)return false;
        worker_.join(); // already signalled; never wait for native camera I/O here
    }
    if(shared_)shared_->reaped();return true;
}
void NativeCameraPlayer::request_stop(){
    // Revocation is linearized under the publication lock before signaling stop.
    if(shared_)shared_->revoke(worker_.joinable());
    if(worker_.joinable())worker_.request_stop();
}
void NativeCameraPlayer::start(rtsp::Uri uri,std::string user,std::string password){
    Secret u{user},p{password};
    if(!poll_cleanup())throw std::runtime_error("RTSP: предыдущий видеосеанс ещё не завершён");
    if(next_generation_==UINT64_MAX)throw std::runtime_error("RTSP: исчерпан номер сеанса");
    auto shared=std::make_shared<Shared>(++next_generation_);shared_=shared;
    try{
        auto launch=std::make_shared<LaunchSecrets>();launch->uri=std::move(uri);launch->user=std::move(user);launch->password=std::move(password);
        worker_=std::jthread([shared,launch=std::move(launch)](std::stop_token stop)mutable{
            try{
                if(stop.stop_requested())return;
                auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw std::runtime_error("COM для H.264 недоступен");struct Com{~Com(){CoUninitialize();}} com;
                auto decoder=std::make_unique<H264Decoder>(); // verify OS capability before contacting camera
                if(stop.stop_requested())return;
                RtspSession session(launch->uri,std::move(launch->user),std::move(launch->password),stop);
                launch.reset(); // only RTSP owns the live credentials now
                shared->phase(stop,CameraPlayPhase::receiving,"RTSP PLAY подтверждён · ожидается фактически декодированный кадр");
                auto last=Clock::now(),reset_window=last;unsigned lost=0,decoded_base=0,resets=0;
                while(!stop.stop_requested()){
                    auto unit=session.receive(stop,std::chrono::milliseconds(180));
                    if(stop.stop_requested())break;
                    if(session.lost()!=lost){
                        if(Clock::now()-reset_window>std::chrono::seconds(10)){reset_window=Clock::now();resets=0;}
                        if(++resets>8)throw std::runtime_error("RTSP: слишком много разрывов видеоданных");
                        decoded_base+=decoder->decoded();decoder=std::make_unique<H264Decoder>();lost=session.lost();
                        shared->phase(stop,CameraPlayPhase::receiving,"RTSP: восстановление после потерь · ожидается ключевой кадр");
                    }
                    if(unit&&!stop.stop_requested()){
                        if(auto frame=decoder->push(*unit)){last=Clock::now();shared->publish(stop,std::move(*frame),decoded_base+decoder->decoded(),lost);}
                    }
                    if(Clock::now()-last>std::chrono::seconds(20))throw std::runtime_error("RTSP: не получен подтверждённый кадр H.264 за 20 секунд");
                }
                session.close();shared->phase(stop,CameraPlayPhase::off,"Отключено");
            }catch(const DecoderUnavailable& e){shared->phase(stop,CameraPlayPhase::failed,e.what(),true);}
            catch(const std::exception& e){shared->phase(stop,CameraPlayPhase::failed,e.what());}
        });
    }catch(...){shared->revoke(false);throw;}
}
void NativeCameraPlayer::start_scoped(rtsp::Uri uri,std::shared_ptr<RawStreamScopeLease> lease,RtspScopedAuth auth,std::function<RtspCredentials()> provider){
    Secret path{uri.target};
    if(!lease||lease->revoked()||!lease->matches_endpoint(uri.host,uri.port)||!rtsp::scoped_path(uri.target)||
       (auth!=RtspScopedAuth::none&&auth!=RtspScopedAuth::digest)||(bool(provider)!=(auth==RtspScopedAuth::digest)))
        throw std::invalid_argument("RTSP: локальный контекст или режим входа не подтверждён");
    if(!poll_cleanup())throw std::runtime_error("RTSP: предыдущий видеосеанс ещё не завершён");
    if(next_generation_==UINT64_MAX)throw std::runtime_error("RTSP: исчерпан номер сеанса");
    auto shared=std::make_shared<Shared>(++next_generation_,std::move(lease));shared_=shared;
    try{
        auto launch=std::make_shared<ScopedLaunch>();launch->uri=std::move(uri);launch->provider=std::move(provider);
        worker_=std::jthread([shared,launch=std::move(launch),auth](std::stop_token stop)mutable{
            try{
                if(stop.stop_requested()||shared->scope->revoked())return;
                auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw DecoderUnavailable("COM для H.264 недоступен");struct Com{~Com(){CoUninitialize();}} com;
                // Build actual OS decoder before session creation/credential
                // release. G1 claims/revalidates physical ownership on its
                // exact connection, not the player or UI thread.
                auto decoder=std::make_unique<H264Decoder>(true);
                if(stop.stop_requested()||shared->scope->revoked())return;
                RtspSession session(launch->uri,shared->scope,auth,std::move(launch->provider),stop);
                launch.reset();
                auto current=[&]{if(!session.scoped_current(stop))throw std::runtime_error("RTSP: локальный сеанс отозван");};
                current();shared->phase(stop,CameraPlayPhase::receiving,"RTSP PLAY подтверждён · ожидаются декодированные пиксели");
                auto last=Clock::now(),reset_window=last;unsigned lost=0,decoded_base=0,resets=0;
                for(;;){
                    current();auto unit=session.receive(stop,std::chrono::milliseconds(180));UnitSecret clear_unit{unit};current();
                    if(session.lost()!=lost){
                        if(Clock::now()-reset_window>std::chrono::seconds(10)){reset_window=Clock::now();resets=0;}
                        if(++resets>8)throw std::runtime_error("RTSP: слишком много разрывов видеоданных");
                        decoded_base+=decoder->decoded();current();decoder=std::make_unique<H264Decoder>(true);current();lost=session.lost();
                        shared->phase(stop,CameraPlayPhase::receiving,"RTSP: восстановление после потерь · ожидается ключевой кадр");
                    }
                    if(unit){
                        current();auto decoded=decoder->push(*unit);
                        if(decoded){FrameSecret clear_pixels{*decoded};current();last=Clock::now();
                            shared->publish(stop,std::move(*decoded),decoded_base+decoder->decoded(),lost);}
                        current();
                    }
                    if(Clock::now()-last>std::chrono::seconds(20))throw std::runtime_error("RTSP: не получен подтверждённый кадр H.264");
                }
            }catch(const DecoderUnavailable&){shared->phase(stop,CameraPlayPhase::failed,"Нативный H.264 decoder Windows недоступен",true);}
            catch(...){
                // Scoped diagnostics contain no path, credentials or received
                // data. Once the exact session exists, its destructor closes
                // without TEARDOWN; a failed duplicate claim never owns or
                // revokes another player's lease.
                shared->phase(stop,CameraPlayPhase::failed,"Локальный видеосеанс завершён или не подтверждён");
            }
        });
    }catch(...){shared->revoke(false);throw;}
}
void NativeCameraPlayer::stop(){
    request_stop();
    // Existing explicit/final cooperative wait. Native codec calls cannot be
    // forcibly cancelled safely in-process; UI hide/leave uses request_stop only.
    if(worker_.joinable())worker_.join();
    if(shared_)shared_->reaped();
}
}
