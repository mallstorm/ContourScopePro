#pragma once
#include "contour/rtsp_wire.hpp"
#include "contour/rtsp_client_win.hpp"
#include "contour/video_pixels.hpp"
#include <memory>
#include <thread>
namespace contour {
enum class CameraPlayPhase{off,connecting,receiving,playing,failed};
struct CameraPlayState{
    CameraPlayPhase phase=CameraPlayPhase::off;
    std::string note="Отключено";
    std::shared_ptr<const CameraFrame> frame;
    unsigned decoded=0,lost=0;
    bool unavailable=false;
    std::uint64_t generation=0;
    bool cleanup_pending=false;
};
class NativeCameraPlayer{
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::jthread worker_;
    std::uint64_t next_generation_=0;
public:
    // Owner-thread methods. The worker owns only shared state, never App/HWND.
    ~NativeCameraPlayer();
    CameraPlayState state()const;
    void start(rtsp::Uri,std::string user,std::string password);
    // Scoped video-only, exact one-use transport; no caller UI callback.
    void start_scoped(rtsp::Uri,std::shared_ptr<RawStreamScopeLease>,RtspScopedAuth,std::function<RtspCredentials()>);
    void request_stop(); // UI: revoke immediately; does not wait or join
    bool poll_cleanup(); // only joins once native thread is actually signalled
    void stop(); // explicit final/test cooperative wait, not UI navigation
};
}
